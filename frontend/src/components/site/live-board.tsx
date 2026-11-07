"use client";

import { useEffect, useState } from "react";

import { leaderboard, liveEvents } from "@/lib/site-data";

import styles from "./live-board.module.css";

const shown = 6;
const stepMs = 2600;
const stepSeconds = 3;

// A kill feed for the whole platform, next to the top of the global ladder
export function LiveBoard() {
  const [first, setFirst] = useState(0);

  useEffect(() => {
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      return;
    }

    const timer = window.setInterval(() => setFirst((value) => value + 1), stepMs);

    return () => window.clearInterval(timer);
  }, []);

  const rows = Array.from({ length: shown }, (_, index) => first - index);

  return (
    <div className={styles.board}>
      <div className={styles.card}>
        <h3>
          <i className={styles.pulse} />
          Live feed
        </h3>

        <ol className={styles.feed}>
          {rows.map((row, index) => {
            const event = liveEvents[((row % liveEvents.length) + liveEvents.length) % liveEvents.length];

            return (
              <li key={row}>
                <b>{event.game}</b>
                <span>{event.text}</span>
                <small>{index === 0 ? "now" : `${index * stepSeconds}s`}</small>
              </li>
            );
          })}
        </ol>
      </div>

      <div className={styles.card}>
        <h3>Global ladder</h3>

        <ol className={styles.ladder}>
          {leaderboard.map((player, index) => (
            <li key={player.name}>
              <em>{index + 1}</em>
              <span>
                <b>{player.name}</b>
                <small>{player.game}</small>
              </span>
              <strong>{player.score}</strong>
            </li>
          ))}
        </ol>
      </div>
    </div>
  );
}
