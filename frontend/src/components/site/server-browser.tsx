"use client";

import { useRegions } from "@/lib/use-regions";

import styles from "./server-browser.module.css";

type Labels = {
  closest: string;
  server: string;
  servers: string;
  measuring: string;
  connection: string;
  jitter: string;
  webtransport: string;
  ready: string;
  missing: string;
};

const signalBars = 4;

function strength(ping: number) {
  return ping <= 30 ? 4 : ping <= 60 ? 3 : ping <= 120 ? 2 : 1;
}

// The server list from a multiplayer menu, with the real regions of this network pinged from the browser of the visitor
export function ServerBrowser({ labels }: { labels: Labels }) {
  const regions = useRegions();

  if (regions === null) {
    return (
      <ul className={styles.list} aria-hidden="true">
        {[0, 1, 2].map((row) => (
          <li key={row} className={styles.waiting} />
        ))}
      </ul>
    );
  }

  const measured = regions.some((region) => region.ping !== null);
  const closest = measured ? regions[0] : undefined;
  const webtransport = typeof WebTransport !== "undefined";

  return (
    <>
      {/* The regions scroll inside the card, a network with many doesn't make the cards beside it taller */}
      <div className={styles.scroll}>
        <ul className={styles.list}>
          {regions.map((region, index) => (
            <li key={region.name} className={measured && index === 0 ? styles.closest : ""}>
              <span className={styles.place}>
                <b>{region.name}</b>
                <small>
                  {[measured && index === 0 ? labels.closest : null, `${region.healthy} ${region.healthy === 1 ? labels.server : labels.servers}`].filter(Boolean).join(" · ")}
                </small>
              </span>

              <span className={styles.ping}>
                {region.ping === null ? labels.measuring : `${region.ping} ms`}
                <span className={styles.signal} aria-hidden="true">
                  {Array.from({ length: signalBars }, (_, bar) => (
                    <i key={bar} className={region.ping !== null && bar < strength(region.ping) ? styles.lit : ""} />
                  ))}
                </span>
              </span>
            </li>
          ))}
        </ul>
      </div>

      {/* What this browser has, like the network page of a game */}
      <h4 className={styles.heading}>{labels.connection}</h4>
      <ul className={styles.list}>
        <li>
          <span className={styles.place}>
            <b>{labels.jitter}</b>
          </span>
          <span className={styles.ping}>{closest?.jitter == null ? labels.measuring : `${closest.jitter} ms`}</span>
        </li>
        <li>
          <span className={styles.place}>
            <b>{labels.webtransport}</b>
          </span>
          <span className={styles.ping}>{webtransport ? labels.ready : labels.missing}</span>
        </li>
      </ul>
    </>
  );
}
