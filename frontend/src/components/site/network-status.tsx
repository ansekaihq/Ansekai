"use client";

import { useEffect, useState } from "react";

import { useRegions } from "@/lib/use-regions";

import styles from "./network-status.module.css";

type Labels = {
  pingTitle: string;
  daysTitle: string;
  operational: string;
  uptime: string;
  incidents: string;
  longest: string;
  daysAgo: string;
  today: string;
  degraded: string;
  underMaintenance: string;
  noData: string;
  quiet: string;
  regionDown: string;
  stopped: string;
  minutes: string;
  hours: string;
};

type Incident = { id: string; kind: "outage" | "maintenance" | "notice"; cause: string; title: string; region: string; startedAt: string; endedAt: string | null };

// What the server counted, a day has every checked minute of every region and the ones that were down
type Status = {
  days: { day: string; checked: number; down: number }[];
  uptime: number | null;
  incidents: Incident[];
  outages: number;
  longestSeconds: number;
  operational: boolean;
  fetchedAt: number; // Ongoing incidents last until this moment
};

// Below this share of down minutes a day reads as a hiccup, above it as an outage
const badShare = 0.05;

function useStatus() {
  const [status, setStatus] = useState<Status | null>(null);

  useEffect(() => {
    let alive = true;

    fetch("/api/site/status", { cache: "no-store" })
      .then((response) => (response.ok ? (response.json() as Promise<Omit<Status, "fetchedAt">>) : null))
      .then((answer) => alive && setStatus(answer && { ...answer, fetchedAt: Date.now() }))
      .catch(() => {});

    return () => {
      alive = false;
    };
  }, []);

  return status;
}

function duration(labels: Labels, seconds: number) {
  const minutes = Math.max(1, Math.round(seconds / 60));

  return minutes < 120 ? labels.minutes.replace("{n}", String(minutes)) : labels.hours.replace("{n}", String(Math.round(minutes / 60)));
}

function incidentTitle(labels: Labels, incident: Incident) {
  return incident.title || (incident.cause === "region_down" ? labels.regionDown.replace("{region}", incident.region) : incident.cause === "stopped" ? labels.stopped : "");
}

export function NetworkStatus({ labels }: { labels: Labels }) {
  // The regions of this network as this browser reaches them, the bars are against the slowest one
  const regions = useRegions() ?? [];
  const slowest = Math.max(1, ...regions.map((region) => region.ping ?? 0));
  const status = useStatus();
  const [hovered, setHovered] = useState<number | null>(null);

  const days = status?.days ?? [];
  const now = status?.fetchedAt ?? 0;
  const maintenance = status?.incidents.some((incident) => incident.kind === "maintenance" && !incident.endedAt && Date.parse(incident.startedAt) <= now);
  const state = !status ? null : !status.operational ? "degraded" : maintenance ? "maintenance" : "operational";

  // The incidents that touched a day, a day is in UTC like the server counts it
  const incidentsOf = (day: string) => {
    const start = Date.parse(`${day}T00:00:00Z`);
    const end = start + 86400000;

    return (status?.incidents ?? []).filter((incident) => Date.parse(incident.startedAt) < end && (incident.endedAt ? Date.parse(incident.endedAt) : now) >= start);
  };

  const shown = hovered === null ? null : days[hovered];
  const shownIncidents = shown ? incidentsOf(shown.day) : [];

  return (
    <div className={styles.grid}>
      <div className={styles.card}>
        <h3>{labels.pingTitle}</h3>

        {/* A name and its ping on one line, the bar under them; many regions scroll inside the card */}
        <ul className={styles.regions}>
          {regions.map((region) => (
            <li key={region.name}>
              <span>{region.name}</span>
              <b>{region.ping === null ? "…" : `${region.ping} ms`}</b>
              <div className={styles.lane}>
                <i style={{ width: `${region.ping === null ? 0 : Math.max(4, (region.ping / slowest) * 100)}%` }} />
              </div>
            </li>
          ))}
        </ul>
      </div>

      <div className={styles.card}>
        <h3>{labels.daysTitle}</h3>

        <p className={styles.state} data-state={state ?? "waiting"}>
          <i aria-hidden="true">{state === "degraded" ? "!" : state === "maintenance" ? "⚙" : <svg aria-hidden="true" viewBox="0 0 16 16"><path d="M4.6 8.4l2.3 2.2 4.5-4.8" /></svg>}</i>
          {state === "degraded" ? labels.degraded : state === "maintenance" ? labels.underMaintenance : state ? labels.operational : "…"}
        </p>

        <div className={styles.timeline} onMouseLeave={() => setHovered(null)}>
          <div className={styles.days}>
            {days.map((day, index) => {
              const share = day.checked > 0 ? day.down / day.checked : 0;
              const kind = day.checked === 0 ? styles.empty : share >= badShare ? styles.down : share > 0 ? styles.degraded : "";

              return (
                <button
                  key={day.day}
                  type="button"
                  className={kind}
                  aria-label={`${day.day}: ${day.checked === 0 ? labels.noData : `${(100 - share * 100).toFixed(2)}%`}`}
                  onMouseEnter={() => setHovered(index)}
                  onFocus={() => setHovered(index)}
                  onBlur={() => setHovered(null)}
                />
              );
            })}
          </div>

          {shown && hovered !== null && (
            <div className={styles.tip} style={{ "--at": `${((hovered + 0.5) / days.length) * 100}%` } as React.CSSProperties} role="status">
              <b>{new Date(`${shown.day}T00:00:00Z`).toLocaleDateString(undefined, { day: "numeric", month: "short", year: "numeric", timeZone: "UTC" })}</b>
              <span>{shown.checked === 0 ? labels.noData : `${labels.uptime} ${(100 - (shown.down / shown.checked) * 100).toFixed(2)}%`}</span>
              {shownIncidents.length === 0
                ? shown.checked > 0 && <small>{labels.quiet}</small>
                : shownIncidents.slice(0, 3).map((incident) => (
                    <small key={incident.id} data-kind={incident.kind}>
                      {incidentTitle(labels, incident)}
                    </small>
                  ))}
            </div>
          )}
        </div>

        <div className={styles.scale}>
          <span>{labels.daysAgo}</span>
          <span>{labels.today}</span>
        </div>

        <dl className={styles.facts}>
          <div>
            <dt>{labels.uptime}</dt>
            <dd>{status?.uptime == null ? "—" : `${(Math.floor(status.uptime * 10000) / 100).toFixed(2)}%`}</dd>
          </div>
          <div>
            <dt>{labels.incidents}</dt>
            <dd>{status ? status.outages : "—"}</dd>
          </div>
          <div>
            <dt>{labels.longest}</dt>
            <dd>{status && status.longestSeconds > 0 ? duration(labels, status.longestSeconds) : "—"}</dd>
          </div>
        </dl>
      </div>
    </div>
  );
}
