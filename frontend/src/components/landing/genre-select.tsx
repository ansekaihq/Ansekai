"use client";

import { useState } from "react";

import { genres } from "@/lib/demo-data";

import styles from "./genre-select.module.css";

export function GenreSelect() {
  const [selected, setSelected] = useState(genres[0]);

  return (
    <div className={styles.select}>
      <div className={styles.roster} role="group" aria-label="Choose a genre">
        {genres.map((genre) => (
          <button
            key={genre.id}
            type="button"
            className={styles.slot}
            aria-pressed={genre.id === selected.id}
            onClick={() => setSelected(genre)}
          >
            <span className={styles.cursor} aria-hidden="true">
              P1
            </span>
            {genre.name}
          </button>
        ))}
      </div>

      <div key={selected.id} className={`${styles.card} pixel-box`}>
        <h3 className={styles.name}>{selected.name}</h3>
        <p className={styles.tagline}>{selected.tagline}</p>

        <dl className={styles.facts}>
          <div>
            <dt>TICK RATE</dt>
            <dd>{selected.tickRate} Hz</dd>
          </div>
          <div>
            <dt>MATCH</dt>
            <dd>{selected.matchSize}</dd>
          </div>
        </dl>

        <ul className={styles.stats}>
          {selected.stats.map((stat) => (
            <li key={stat.label}>
              <span>{stat.label}</span>
              <span className={styles.meter}>
                <i style={{ transform: `scaleX(${stat.value / 100})` }} />
              </span>
            </li>
          ))}
        </ul>

        <p className={styles.loadout}>
          LOADOUT
          {selected.loadout.map((item) => (
            <span key={item}>{item}</span>
          ))}
        </p>
      </div>
    </div>
  );
}
