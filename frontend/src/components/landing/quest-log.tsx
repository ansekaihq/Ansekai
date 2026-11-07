import { Reveal } from "@/components/motion/reveal";
import { quests } from "@/lib/demo-data";

import styles from "./quest-log.module.css";

export function QuestLog() {
  return (
    <ol className={styles.log}>
      {quests.map((quest, index) => (
        <li key={quest.title}>
          <Reveal delay={index * 80} className={`${styles.quest} ${quest.done ? styles.done : ""}`}>
            <span className={styles.box} aria-hidden="true">
              {quest.done ? "✓" : ""}
            </span>
            <div>
              <h3>{quest.title}</h3>
              <p>{quest.detail}</p>
            </div>
            <span className={styles.xp}>+{quest.xp} XP</span>
          </Reveal>
        </li>
      ))}
    </ol>
  );
}
