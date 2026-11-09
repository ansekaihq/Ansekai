import { networkRegions } from "@/lib/site-data";

import styles from "./server-browser.module.css";

const signalBars = 4;

function strength(ping: number) {
  return ping <= 15 ? 4 : ping <= 20 ? 3 : ping <= 30 ? 2 : 1;
}

// The server list from a multiplayer menu, the closest region is already picked
export function ServerBrowser({ closest, online }: { closest: string; online: string }) {
  return (
    <ul className={styles.list}>
      {networkRegions.map((region, index) => (
        <li key={region.name} className={index === 0 ? styles.closest : ""}>
          <span className={styles.place}>
            <b>{region.name}</b>
            <small>{index === 0 ? closest : `${region.players} ${online}`}</small>
          </span>

          <span className={styles.ping}>
            {region.ping} ms
            <span className={styles.signal} aria-hidden="true">
              {Array.from({ length: signalBars }, (_, bar) => (
                <i key={bar} className={bar < strength(region.ping) ? styles.lit : ""} />
              ))}
            </span>
          </span>
        </li>
      ))}
    </ul>
  );
}
