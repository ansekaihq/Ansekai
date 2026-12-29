import type { ReactNode } from "react";

import styles from "./forms.module.css";

export type Tone = "good" | "wait" | "bad";

// A tick or a cross, drawn and never a letter: a screen reader would read its name out loud
export function Mark({ good }: { good: boolean }) {
  return (
    <svg viewBox="0 0 24 24" aria-hidden="true">
      <path d={good ? "M6 12.5l4 4 8-9" : "M8 8l8 8M16 8l-8 8"} />
    </svg>
  );
}

// A state in a word or two. With a mark it says whether something is there
export function Tag({ tone, mark = false, children }: { tone?: Tone; mark?: boolean; children: ReactNode }) {
  return (
    <span className={styles.tag} data-tone={tone}>
      {mark && <Mark good={tone === "good"} />}
      {children}
    </span>
  );
}

// The card of an answer that isn't there yet, or didn't come
export function WaitingCard({ title, failed, words }: { title: string; failed: boolean; words: { loading: string; failed: string } }) {
  return (
    <section className={`${styles.card} ${styles.waits}`} aria-busy={!failed}>
      <h2>{title}</h2>
      <p className={failed ? styles.problem : styles.soft} role={failed ? "alert" : "status"}>
        {failed ? words.failed : words.loading}
      </p>
    </section>
  );
}

// What came of the last press, beside its button
export function Said({ text, problem = false }: { text: string; problem?: boolean }) {
  return (
    <span className={problem ? styles.problem : styles.said} role={problem ? "alert" : "status"}>
      {text}
    </span>
  );
}
