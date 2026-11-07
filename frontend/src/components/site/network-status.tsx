import { degradedDay, networkRegions } from "@/lib/site-data";

import styles from "./network-status.module.css";

const days = 90;
const slowest = Math.max(...networkRegions.map((region) => region.ping));

export function NetworkStatus() {
  return (
    <div className={styles.grid}>
      <div className={styles.card}>
        <h3>Median ping by region</h3>

        <ul className={styles.regions}>
          {networkRegions.map((region) => (
            <li key={region.name}>
              <span>{region.name}</span>
              <div className={styles.lane}>
                <i style={{ width: `${(region.ping / slowest) * 100}%` }} />
              </div>
              <b>{region.ping} ms</b>
              <small>{region.players} online</small>
            </li>
          ))}
        </ul>
      </div>

      <div className={styles.card}>
        <h3>Last 90 days</h3>

        <p className={styles.state}>
          <i aria-hidden="true">✓</i>
          All systems operational
        </p>

        <div className={styles.days} role="img" aria-label={`Operational for 89 of the last ${days} days, one day degraded`}>
          {Array.from({ length: days }, (_, day) => {
            const degraded = day === degradedDay;

            return <i key={day} className={degraded ? styles.degraded : ""} title={`${days - day} days ago: ${degraded ? "Degraded for 12 minutes" : "Operational"}`} />;
          })}
        </div>

        <div className={styles.scale}>
          <span>90 days ago</span>
          <span>Today</span>
        </div>

        <dl className={styles.facts}>
          <div>
            <dt>Uptime</dt>
            <dd>99.98%</dd>
          </div>
          <div>
            <dt>Incidents</dt>
            <dd>1</dd>
          </div>
          <div>
            <dt>Longest</dt>
            <dd>12 min</dd>
          </div>
        </dl>
      </div>
    </div>
  );
}
