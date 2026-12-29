"use client";

import { useEffect, useState } from "react";

import styles from "./account.module.css";

// The docs have an MCP server of their own that nobody signs in to, so it never shows up among the connected apps: only its address stands here
export function DocsAddress({ address }: { address: string }) {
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
      await navigator.clipboard.writeText(address);
      setState("copied");
    } catch {
      setState("failed");
    }
  }

  return (
    <div className={`${styles.row} ${styles.docs}`}>
      <span className={styles.app}>
        <b>The docs for your AI assistant</b>
        <small>{address} · no sign in needed</small>
      </span>
      <button type="button" className={styles.quiet} onClick={() => void copy()}>
        <span aria-live="polite">{state === "copied" ? "Copied" : state === "failed" ? "Couldn't copy" : "Copy address"}</span>
      </button>
    </div>
  );
}
