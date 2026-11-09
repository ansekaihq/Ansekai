"use client";

import { useEffect, useRef, useState, type ReactNode } from "react";

import styles from "./save-slots.module.css";

type Slot = { name: string; value: string; label: string; scene: "meadow" | "peaks" | "lake" };

const stepMs = 2800; // The cursor moves on like a menu that plays itself
const saveMs = 1100; // Saving, then saved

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
export function SaveSlots({ slots }: { slots: Slot[] }) {
  const element = useRef<HTMLDivElement>(null);
  const [active, setActive] = useState(0);
  const [saving, setSaving] = useState(false);
  const [running, setRunning] = useState(false);
  const held = useRef(false); // The pointer chose a slot, the menu waits for it to leave

  useEffect(() => {
    const observer = new IntersectionObserver(([entry]) => setRunning(entry.isIntersecting));

    if (element.current) {
      observer.observe(element.current);
    }

    return () => observer.disconnect();
  }, []);

  useEffect(() => {
    if (!running || window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      return;
    }

    const timers: number[] = [];

    const save = () => {
      setSaving(true);
      timers.push(window.setTimeout(() => setSaving(false), saveMs));
    };

    timers.push(window.setTimeout(save, 300));
    timers.push(
      window.setInterval(() => {
        if (held.current) {
          return;
        }

        setActive((current) => (current + 1) % slots.length);
        save();
      }, stepMs),
    );

    return () => timers.forEach((timer) => window.clearTimeout(timer));
  }, [running, slots.length]);

  return (
    <div ref={element} className={styles.screen}>
      <p className={styles.heading}>
        Load game
        <span>{slots.length} files</span>
      </p>

      <ol className={styles.list}>
        {slots.map((slot, index) => {
          const here = index === active;

          return (
            <li
              key={slot.name}
              className={`${styles.slot} ${here ? styles.active : ""}`}
              onPointerEnter={() => {
                held.current = true;
                setActive(index);
              }}
              onPointerLeave={() => {
                held.current = false;
              }}
            >
              <svg className={styles.scene} viewBox="0 0 160 100" preserveAspectRatio="xMidYMid slice" aria-hidden="true">
                {scenes[slot.scene]}
              </svg>

              <div className={styles.text}>
                <small>{slot.name}</small>
                <b>{slot.value}</b>
                <span>{slot.label}</span>
              </div>

              <span className={styles.state} aria-hidden="true">
                {here && saving ? (
                  <>
                    <i className={styles.crystal} />
                    Saving
                  </>
                ) : (
                  <>
                    <i className={styles.done} />
                    Saved
                  </>
                )}
              </span>
            </li>
          );
        })}
      </ol>
    </div>
  );
}
