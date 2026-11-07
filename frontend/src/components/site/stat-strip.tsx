import { headlineStats } from "@/lib/site-data";

import styles from "./stat-strip.module.css";

export function StatStrip() {
  return (
    <dl className={styles.strip}>
      {headlineStats.map((stat) => (
        <div key={stat.label}>
          <dd>{stat.value}</dd>
          <dt>{stat.label}</dt>
        </div>
      ))}
    </dl>
  );
}
