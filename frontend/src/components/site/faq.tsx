import { questions } from "@/lib/site-data";

import styles from "./faq.module.css";

export function Faq() {
  return (
    <div className={styles.faq}>
      {questions.map((item) => (
        <details key={item.question} name="faq">
          <summary>{item.question}</summary>
          <p>{item.answer}</p>
        </details>
      ))}
    </div>
  );
}
