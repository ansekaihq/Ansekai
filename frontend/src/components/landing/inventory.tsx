import { Reveal } from "@/components/motion/reveal";
import { items } from "@/lib/demo-data";

import styles from "./inventory.module.css";

const stars = { Common: 1, Rare: 2, Epic: 3, Legendary: 4 };

export function Inventory() {
  return (
    <ul className={styles.grid}>
      {items.map((item, index) => (
        <li key={item.name}>
          <Reveal delay={index * 60} className={`${styles.item} ${styles[item.rarity.toLowerCase()]}`}>
            <span className={styles.icon} aria-hidden="true">
              {item.icon}
            </span>
            <h3>{item.name}</h3>
            <p className={styles.rarity}>
              {"★".repeat(stars[item.rarity])} {item.rarity}
            </p>
            <p className={styles.effect}>{item.effect}</p>
            <p className={styles.lore}>{item.lore}</p>
          </Reveal>
        </li>
      ))}
    </ul>
  );
}
