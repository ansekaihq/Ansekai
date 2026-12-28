import type { Language } from "@/lib/i18n";
import type { AdminJam } from "@/lib/jams";

import { givesOf, stateOf, whenOf, type JamWords } from "./jam-tools";
import styles from "./jams.module.css";

// What a jam gives in one line of its own
export function JamGives({ jam, words, language }: { jam: AdminJam; words: JamWords; language: Language }) {
  const line = givesOf(jam.limits, words, language);

  return <small>{line.charAt(0).toLocaleUpperCase(language) + line.slice(1)}</small>;
}

// How many places are taken, in words and as a thin line
export function JamPlaces({ jam, words }: { jam: AdminJam; words: JamWords }) {
  return (
    <span className={styles.places}>
      {words.places.replace("{taken}", String(jam.members)).replace("{seats}", String(jam.seats))}
      <i className={styles.meter} aria-hidden="true">
        <i style={{ width: `${Math.min(100, (jam.members / jam.seats) * 100)}%` }} />
      </i>
    </span>
  );
}

// Whether people can join, a dot and a word, and until when it runs
export function JamState({ jam, words, language }: { jam: AdminJam; words: JamWords; language: Language }) {
  const state = stateOf(jam);

  return (
    <span className={styles.state} data-state={state}>
      <b>{words.states[state]}</b>
      <small>{(jam.over ? words.ended : words.until).replace("{date}", whenOf(jam.endsAt, language))}</small>
    </span>
  );
}
