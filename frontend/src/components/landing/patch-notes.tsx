import { Reveal } from "@/components/motion/reveal";
import { patchNotes } from "@/lib/demo-data";

import styles from "./patch-notes.module.css";

export function PatchNotes() {
  return (
    <ol className={styles.notes}>
      {patchNotes.map((patch, index) => (
        <li key={patch.version}>
          <Reveal delay={index * 80} className={styles.patch}>
            <span className={styles.version}>v{patch.version}</span>
            <div>
              <h3>{patch.title}</h3>
              <ul>
                {patch.notes.map((note) => (
                  <li key={note}>{note}</li>
                ))}
              </ul>
            </div>
          </Reveal>
        </li>
      ))}
    </ol>
  );
}
