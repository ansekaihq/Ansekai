"use client";

import { degradedDay } from "@/lib/site-data";
import { useRegions } from "@/lib/use-regions";

import styles from "./network-status.module.css";

const days = 90;

type Labels = { pingTitle: string; daysTitle: string; operational: string; uptime: string; incidents: string; longest: string; daysAgo: string; today: string };

export function NetworkStatus({ labels }: { labels: Labels }) {
  // The regions of this network as this browser reaches them, the bars are against the slowest one
  const regions = useRegions() ?? [];
  const slowest = Math.max(1, ...regions.map((region) => region.ping ?? 0));

  return (
    <div className={styles.grid}>
      <div className={styles.card}>
        <h3>{labels.pingTitle}</h3>

        <ul className={styles.regions}>
          {regions.map((region) => (
            <li key={region.name}>
              <span>{region.name}</span>
              <div className={styles.lane}>
                <i style={{ width: `${region.ping === null ? 0 : Math.max(4, (region.ping / slowest) * 100)}%` }} />
              </div>
              <b>{region.ping === null ? "…" : `${region.ping} ms`}</b>
            </li>
          ))}
        </ul>
      </div>

      <div className={styles.card}>
        <h3>{labels.daysTitle}</h3>

        <p className={styles.state}>
          <i aria-hidden="true">✓</i>
          {labels.operational}
        </p>

        <div className={styles.days} role="img" aria-label={`Operational for 89 of the last ${days} days, one day degraded`}>
          {Array.from({ length: days }, (_, day) => {
            const degraded = day === degradedDay;

            return <i key={day} className={degraded ? styles.degraded : ""} title={`${days - day} days ago: ${degraded ? "Degraded for 12 minutes" : "Operational"}`} />;
          })}
        </div>

        <div className={styles.scale}>
          <span>{labels.daysAgo}</span>
          <span>{labels.today}</span>
        </div>

        <dl className={styles.facts}>
          <div>
            <dt>{labels.uptime}</dt>
            <dd>99.98%</dd>
          </div>
          <div>
            <dt>{labels.incidents}</dt>
            <dd>1</dd>
          </div>
          <div>
            <dt>{labels.longest}</dt>
            <dd>12 min</dd>
          </div>
        </dl>
      </div>
    </div>
  );
}
