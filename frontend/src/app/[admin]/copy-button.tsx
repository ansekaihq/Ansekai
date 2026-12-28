"use client";

import { useEffect, useState } from "react";

import styles from "./jams.module.css";

// Copies a text and says for a moment whether that worked, a browser may refuse it
export function CopyButton({ text, label, words }: { text: string; label: string; words: { copied: string; copyFailed: string } }) {
  const [state, setState] = useState<"ready" | "copied" | "failed">("ready");

  useEffect(() => {
    if (state === "ready") {
      return;
    }

    const timer = window.setTimeout(() => setState("ready"), 2500);

    return () => window.clearTimeout(timer);
  }, [state]);

  async function copy() {
    try {
      await navigator.clipboard.writeText(text);
      setState("copied");
    } catch {
      setState("failed");
    }
  }

  return (
    <button className={styles.plain} type="button" onClick={() => void copy()}>
      <span aria-live="polite">{state === "copied" ? words.copied : state === "failed" ? words.copyFailed : label}</span>
    </button>
  );
}
