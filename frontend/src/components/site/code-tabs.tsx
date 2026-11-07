"use client";

import { useState } from "react";

import { codeSamples } from "@/lib/site-data";

import styles from "./code-tabs.module.css";

export function CodeTabs() {
  const [active, setActive] = useState(0);

  return (
    <div className={styles.window}>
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
