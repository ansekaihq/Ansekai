import styles from "./game-marquee.module.css";

// The list runs twice, so the loop has no visible seam
export function GameMarquee({ label, games }: { label: string; games: { name: string; genre: string }[] }) {
  return (
    <div className={styles.marquee} aria-label={label}>
      <ul className={styles.row}>
        {[...games, ...games].map((game, index) => (
          <li key={index} aria-hidden={index >= games.length}>
            <b>{game.name}</b>
            <span>{game.genre}</span>
          </li>
        ))}
      </ul>
    </div>
  );
}
