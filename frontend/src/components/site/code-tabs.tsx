"use client";

import { useState } from "react";

import { codeSamples } from "@/lib/site-data";

import styles from "./code-tabs.module.css";

// Fill takes the height of the box around it and scrolls the code inside, the window then never sets the height of its row
export function CodeTabs({ fill = false }: { fill?: boolean }) {
  const [active, setActive] = useState(0);

  return (
    <div className={fill ? `${styles.window} ${styles.fill}` : styles.window}>
      <div className={styles.tabs} role="group" aria-label="Language">
        {codeSamples.map((sample, index) => (
          <button key={sample.label} type="button" aria-pressed={index === active} onClick={() => setActive(index)}>
            {sample.label}
          </button>
        ))}
      </div>

      <pre key={active} className={styles.code}>
        <code>{codeSamples[active].code}</code>
      </pre>
    </div>
  );
}
