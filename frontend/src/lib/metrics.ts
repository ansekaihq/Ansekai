import type { MetricPoint } from "@/components/metric-chart";

// The points of the server or of a game, as /api/admin/metrics and /api/game/metrics give them; times in seconds
export type MetricSeries = { resolution: number; span: number; points: MetricPoint[] };

export type MetricRange = "1h" | "24h" | "7d" | "30d" | "90d";

export function count(language: string) {
  const format = new Intl.NumberFormat(language, { notation: "compact", maximumFractionDigits: 1 });

  return (value: number) => format.format(value);
}

export function milliseconds(value: number) {
  return value >= 1000 ? `${(value / 1000).toFixed(1)} s` : `${value > 0 && value < 10 ? value.toFixed(1) : Math.round(value)} ms`;
}

export function percent(value: number) {
  return `${value > 0 && value < 10 ? value.toFixed(1) : Math.round(value)}%`;
}

export function bytes(value: number) {
  const units = ["B", "KB", "MB", "GB", "TB"];
  let unit = 0;

  while (value >= 1024 && unit < units.length - 1) {
    value /= 1024;
    unit++;
  }

  return `${value < 10 && unit > 0 ? value.toFixed(1) : Math.round(value)} ${units[unit]}`;
}
