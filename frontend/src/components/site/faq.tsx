"use client";

import { useState } from "react";

import { questions } from "@/lib/site-data";

import styles from "./faq.module.css";

// One answer stays open at a time, the row height slides between closed and open
export function Faq() {
  const [open, setOpen] = useState<number | null>(null);

  return (
    <div className={styles.faq}>
      {questions.map((item, index) => {
        const opened = index === open;

        return (
          <div key={item.question} className={`${styles.item} ${opened ? styles.opened : ""}`}>
            <h3>
              <button type="button" aria-expanded={opened} aria-controls={`faq-${index}`} onClick={() => setOpen(opened ? null : index)}>
                {item.question}
                <i aria-hidden="true" />
              </button>
            </h3>

            <div id={`faq-${index}`} className={styles.answer}>
              <div>
                <p>{item.answer}</p>
              </div>
            </div>
          </div>
        );
      })}
    </div>
  );
}
