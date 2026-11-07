import { sampleGames } from "@/lib/site-data";

import styles from "./game-marquee.module.css";

// The list runs twice, so the loop has no visible seam
export function GameMarquee() {
  return (
    <div className={styles.marquee} aria-label="Games running on Anteiku">
      <ul className={styles.row}>
        {[...sampleGames, ...sampleGames].map((game, index) => (
          <li key={index} aria-hidden={index >= sampleGames.length}>
            <b>{game.name}</b>
            <span>{game.genre}</span>
          </li>
        ))}
      </ul>
    </div>
  );
}
