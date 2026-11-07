"use client";

import { useEffect, useState } from "react";

import { npcQuotes } from "@/lib/demo-data";

import styles from "./npc-dialog.module.css";

const lettersPerStep = 2;
const stepMs = 28;

// The box every RPG has, the text types itself and a click moves to the next person
export function NpcDialog() {
  const [index, setIndex] = useState(0);
  const [letters, setLetters] = useState(0);

  const npc = npcQuotes[index];
  const finished = letters >= npc.text.length;

  useEffect(() => {
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      const reveal = setTimeout(() => setLetters(npc.text.length), 0);
      return () => clearTimeout(reveal);
    }

    if (finished) {
      return;
    }

    const timer = setTimeout(() => setLetters((count) => count + lettersPerStep), stepMs);

    return () => clearTimeout(timer);
  }, [finished, letters, npc]);

  function next() {
    if (!finished) {
      setLetters(npc.text.length);
      return;
    }

    setIndex((current) => (current + 1) % npcQuotes.length);
    setLetters(0);
  }

  return (
    <button className={`${styles.dialog} pixel-box`} type="button" onClick={next}>
      <span className={styles.portrait} aria-hidden="true">
        {npc.face}
      </span>

      <span className={styles.body}>
        <span className={styles.name}>{npc.name}</span>
        <span className={styles.role}>{npc.role}</span>
        <span className={styles.text}>{npc.text.slice(0, letters)}</span>
      </span>

      <span className={styles.next} aria-hidden="true">
        {finished ? "▼" : ""}
      </span>
    </button>
  );
}
