import { genres } from "@/lib/site-data";

import styles from "./genre-grid.module.css";

export function GenreGrid() {
  return (
    <ul className={styles.grid}>
      {genres.map((genre) => (
        <li key={genre.name} style={{ background: genre.tone }}>
          <h3>{genre.name}</h3>
          <b>{genre.players}</b>
          <small>players in a room</small>
          <span>{genre.tick}</span>
        </li>
      ))}
    </ul>
  );
}
