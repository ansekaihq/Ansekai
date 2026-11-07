"use client";

import { useState } from "react";

import { cheatCodes } from "@/lib/demo-data";

import styles from "./cheat-codes.module.css";

export function CheatCodes() {
  const [selected, setSelected] = useState(cheatCodes[0]);

  return (
    <div className={`${styles.terminal} pixel-box`}>
      <div className={styles.tabs} role="group" aria-label="Choose a language">
        {cheatCodes.map((code) => (
          <button key={code.id} type="button" aria-pressed={code.id === selected.id} onClick={() => setSelected(code)}>
            {code.label}
          </button>
        ))}
      </div>

      <pre key={selected.id} className={styles.code}>
        <code>{selected.code}</code>
      </pre>
    </div>
  );
}
