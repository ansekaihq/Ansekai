import Link from "next/link";

import { Reveal } from "@/components/motion/reveal";
import { difficulties } from "@/lib/demo-data";

import styles from "./difficulty.module.css";

export function Difficulty() {
  return (
    <ul className={styles.grid}>
      {difficulties.map((level, index) => (
        <li key={level.name}>
          <Reveal delay={index * 80} className={`${styles.card} ${level.featured ? styles.featured : ""}`}>
            <p className={styles.level}>
              {level.name}
              {level.featured && <span>RECOMMENDED</span>}
            </p>
            <h3>{level.title}</h3>
            <p className={styles.price}>
              {level.price} <small>{level.note}</small>
            </p>
            <ul className={styles.perks}>
              {level.perks.map((perk) => (
                <li key={perk}>{perk}</li>
              ))}
            </ul>
            <Link className={styles.pick} href="/login">
              SELECT
            </Link>
          </Reveal>
        </li>
      ))}
    </ul>
  );
}
