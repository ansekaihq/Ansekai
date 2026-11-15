import type { ReactNode } from "react";

import styles from "./save-slots.module.css";

type Slot = { name: string; value: string; label: string; scene: "meadow" | "peaks" | "lake" };

const scenes: Record<Slot["scene"], ReactNode> = {
  meadow: (
    <>
      <rect width="160" height="100" fill="#cfe9f7" />
      <circle cx="122" cy="28" r="12" fill="#ffe08a" />
      <path d="M0 70 C 30 52, 60 58, 90 68 S 140 60, 160 64 V100 H0 Z" fill="#9fd5ad" />
      <path d="M0 84 C 40 70, 90 76, 160 80 V100 H0 Z" fill="#7cc391" />
      <circle cx="34" cy="62" r="7" fill="#5fae78" />
      <circle cx="44" cy="58" r="9" fill="#6bbb84" />
    </>
  ),
  peaks: (
    <>
      <rect width="160" height="100" fill="#dfe8fb" />
      <path d="M-10 100 L45 34 L80 72 L112 30 L170 100 Z" fill="#b7c6e6" />
      <path d="M45 34 L58 50 L50 48 L40 54 Z M112 30 L126 47 L116 45 L104 50 Z" fill="#fff" />
      <path d="M0 100 C 40 84, 110 88, 160 82 V100 Z" fill="#f4f7fd" />
    </>
  ),
  lake: (
    <>
      <rect width="160" height="100" fill="#2b2a52" />
      <circle cx="30" cy="22" r="1.6" fill="#fff" />
      <circle cx="70" cy="14" r="1.2" fill="#fff" />
      <circle cx="104" cy="26" r="1.4" fill="#fff" />
      <circle cx="136" cy="16" r="9" fill="#f5e9c0" />
      <path d="M0 62 C 40 50, 90 54, 160 58 V100 H0 Z" fill="#3c3a6e" />
      <path d="M0 74 C 50 68, 110 70, 160 74 V100 H0 Z" fill="#5b6fb0" />
      <path d="M60 82 h40 M70 88 h22" stroke="#f5e9c0" strokeWidth="2" strokeLinecap="round" opacity="0.6" />
    </>
  ),
};

// A load screen of a game, the files of the store sit in its slots
export function SaveSlots({ heading, files, saved, slots }: { heading: string; files: string; saved: string; slots: Slot[] }) {
  return (
    <div className={styles.screen}>
      <p className={styles.heading}>
        {heading}
        <span>
          {slots.length} {files}
        </span>
      </p>

      <ol className={styles.list}>
        {slots.map((slot, index) => (
          <li key={index} className={styles.slot}>
            <svg className={styles.scene} viewBox="0 0 160 100" preserveAspectRatio="xMidYMid slice" aria-hidden="true">
              {scenes[slot.scene]}
            </svg>

            <div className={styles.text}>
              <small>{slot.name}</small>
              <b>{slot.value}</b>
              <span>{slot.label}</span>
            </div>

            <span className={styles.state} aria-hidden="true">
              <i className={styles.done}>
                <svg viewBox="0 0 16 16"><path d="M4.6 8.4l2.3 2.2 4.5-4.8" /></svg>
              </i>
              {saved}
            </span>
          </li>
        ))}
      </ol>
    </div>
  );
}
