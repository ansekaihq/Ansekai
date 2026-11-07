import { tickerEvents } from "@/lib/demo-data";

import styles from "./ticker.module.css";

export function Ticker() {
  const events = [...tickerEvents, ...tickerEvents];

  return (
    <div className={styles.ticker} aria-hidden="true">
      <div className={styles.track}>
        {events.map((event, index) => (
          <span key={index}>
            <i />
            {event}
          </span>
        ))}
      </div>
    </div>
  );
}
