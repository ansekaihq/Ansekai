import { Reveal } from "@/components/motion/reveal";
import { leaderboard } from "@/lib/demo-data";

import styles from "./leaderboard.module.css";

export function Leaderboard() {
  return (
    <Reveal className={styles.scroll}>
      <table className={styles.table}>
        <thead>
          <tr>
            <th scope="col">RANK</th>
            <th scope="col">GAME</th>
            <th scope="col">STUDIO</th>
            <th scope="col">GENRE</th>
            <th scope="col">PLAYERS</th>
            <th scope="col">UPTIME</th>
          </tr>
        </thead>
        <tbody>
          {leaderboard.map((row) => (
            <tr key={row.game}>
              <td className={styles.rank}>{String(row.rank).padStart(2, "0")}</td>
              <td className={styles.game}>{row.game}</td>
              <td>{row.studio}</td>
              <td>{row.genre}</td>
              <td>{row.players}</td>
              <td>{row.uptime}</td>
            </tr>
          ))}
        </tbody>
      </table>
    </Reveal>
  );
}
