"use client";

import { useEffect, useState } from "react";

import { MetricChart, type MetricLine } from "@/components/metric-chart";
import type { dictionaries } from "@/lib/i18n";
import { bytes, count, milliseconds, percent, type MetricRange, type MetricSeries } from "@/lib/metrics";

import styles from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];

const kRanges: MetricRange[] = ["1h", "24h", "7d", "30d", "90d"];

// The graphs of a server of the network, a point a minute for two days and a point an hour for three months
export function AdminMetrics({ adminPath, words, language }: { adminPath: string; words: Words; language: string }) {
  const [range, setRange] = useState<MetricRange>("24h");
  const [node, setNode] = useState("");
  const [nodes, setNodes] = useState<string[]>([]);
  const [series, setSeries] = useState<MetricSeries | null>(null);
  const [failed, setFailed] = useState(false);

  useEffect(() => {
    let active = true;

    const load = () =>
      fetch(`/api/admin/metrics?${new URLSearchParams({ range, node })}`, { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" })
        .then((response) => (response.ok ? (response.json() as Promise<{ node: string; nodes: string[]; series: MetricSeries }>) : Promise.reject(new Error())))
        .then((body) => {
          if (active) {
            setSeries(body.series);
            setNodes(body.nodes);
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
  }, [adminPath, range, node]);

  const amount = count(language);
  const per = series && series.resolution >= 3600 ? words.metricsPerHour : words.metricsPerMinute;
  const points = series?.points ?? [];
  const sum = (key: string) => points.reduce((total, point) => total + (point[key] ?? 0), 0);
  const peak = (key: string) => points.reduce((most, point) => Math.max(most, point[key] ?? 0), 0);
  const last = points.length > 0 ? points[points.length - 1] : undefined;
  const requests = sum("requests");

  // The range in a few numbers above the graphs: now for what is live, totals and peaks for the rest
  const tiles = [
    { label: words.metricsRequests, value: amount(requests), note: requests > 0 ? `${((sum("errors") / requests) * 100).toFixed(1)} % ${words.metricsErrors.toLowerCase()}` : "" },
    { label: "p95", value: milliseconds(last?.p95 ?? 0), note: `${words.metricsLatency.toLowerCase()} · max ${milliseconds(peak("p95"))}` },
    { label: words.metricsConnections, value: amount(last?.connections ?? 0), note: `max ${amount(peak("connections"))}` },
    { label: words.metricsRooms, value: amount(last?.rooms ?? 0), note: `${amount(last?.roomPlayers ?? 0)} ${words.metricsRoomPlayers.toLowerCase()}` },
    { label: words.metricsCpu, value: percent(last?.cpu ?? 0), note: `max ${percent(peak("cpu"))}` },
    { label: words.metricsMemory, value: bytes(last?.memory ?? 0), note: `${words.metricsDisk} ${percent(last?.disk ?? 0)}` },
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
      language={language}
      empty={words.metricsEmpty}
    />
  );

  return (
    <section className={styles.statsPage} aria-label={words.stats}>
      <div className={styles.metricsBar}>
        <div className={styles.segmented} role="group" aria-label={words.metricsRange}>
          {kRanges.map((value) => (
            <button key={value} type="button" aria-pressed={range === value} onClick={() => setRange(value)}>
              {value}
            </button>
          ))}
        </div>

        {nodes.length > 1 && (
          <label className={styles.metricsNode}>
            <span>{words.metricsNode}</span>
            <select value={node} onChange={(event) => setNode(event.target.value)}>
              {nodes.map((name, index) => (
                <option key={name} value={index === 0 ? "" : name}>
                  {name}
                </option>
              ))}
            </select>
          </label>
        )}
      </div>

      {failed && <p className={styles.problem}>{words.failed}</p>}

      <dl className={styles.statTiles}>
        {tiles.map((tile) => (
          <div key={tile.label}>
            <dt>{tile.label}</dt>
            <dd>{series ? tile.value : "–"}</dd>
            <small>{series ? tile.note : " "}</small>
          </div>
        ))}
      </dl>

      <div className={styles.metricsGrid}>
        {chart(`${words.metricsRequests} ${per}`, [
          { key: "requests", label: words.metricsRequests, slot: 1 },
          { key: "errors", label: words.metricsErrors, slot: 2 },
        ], amount)}
        {chart(words.metricsLatency, [
          { key: "p50", label: "p50", slot: 1 },
          { key: "p95", label: "p95", slot: 2 },
          { key: "p99", label: "p99", slot: 3 },
        ], milliseconds)}
        {chart(words.metricsConnections, [{ key: "connections", label: words.metricsConnections, slot: "one" }], amount)}
        {chart(words.metricsRooms, [
          { key: "rooms", label: words.metricsRooms, slot: 1 },
          { key: "roomPlayers", label: words.metricsRoomPlayers, slot: 2 },
        ], amount)}
        {chart(`${words.metricsRoomTraffic} ${per}`, [
          { key: "roomSent", label: words.metricsRoomSent, slot: 1 },
          { key: "roomReceived", label: words.metricsRoomReceived, slot: 2 },
        ], bytes)}
        {chart(`${words.metricsLateTicks} ${per}`, [{ key: "lateTicks", label: words.metricsLateTicks, slot: "one" }], amount)}
        {chart(words.metricsTickTime, [{ key: "tickP95", label: "p95", slot: "one" }], milliseconds)}
        {chart(words.metricsCpu, [{ key: "cpu", label: words.metricsCpu, slot: "one" }], percent)}
        {chart(words.metricsMemory, [{ key: "memory", label: words.metricsMemory, slot: "one" }], bytes)}
        {chart(`${words.metricsQueries} ${per}`, [
          { key: "queries", label: words.metricsQueries, slot: 1 },
          { key: "queryFailed", label: words.metricsErrors, slot: 2 },
        ], amount)}
        {chart(words.metricsQueryTime, [{ key: "queryMs", label: words.metricsQueryTime, slot: "one" }], milliseconds)}
        {chart(`${words.metricsRuns} ${per}`, [
          { key: "runs", label: words.metricsRuns, slot: 1 },
          { key: "runErrors", label: words.metricsErrors, slot: 2 },
        ], amount)}
        {chart(words.metricsDisk, [{ key: "disk", label: words.metricsDisk, slot: "one" }], percent)}
      </div>
    </section>
  );
}
