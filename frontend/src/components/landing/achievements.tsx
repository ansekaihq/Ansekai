"use client";

import { useEffect, useRef, useState } from "react";

import styles from "./achievements.module.css";

type Toast = {
  id: number;
  title: string;
};

const stages: Record<string, string> = {
  "SELECT YOUR GENRE": "First Steps",
  "BOSS FIGHT": "Brave Enough",
  "HIGH SCORES": "Halfway There",
  "CONTINUE?": "Read The Whole Manual",
};

const secretCode = ["ArrowUp", "ArrowUp", "ArrowDown", "ArrowDown", "ArrowLeft", "ArrowRight", "ArrowLeft", "ArrowRight", "b", "a"];

// Reaching a stage pops the same toast a console would, and the old code still does something
export function Achievements() {
  const [toasts, setToasts] = useState<Toast[]>([]);
  const nextId = useRef(0);

  useEffect(() => {
    const seen = new Set<string>();
    let progress = 0;
    const timers: ReturnType<typeof setTimeout>[] = [];

    const unlock = (title: string) => {
      const id = nextId.current++;

      setToasts((current) => [...current, { id, title }]);
      timers.push(setTimeout(() => setToasts((current) => current.filter((toast) => toast.id !== id)), 3600));
    };

    const observer = new IntersectionObserver(
      (entries) => {
        for (const entry of entries) {
          const stage = (entry.target as HTMLElement).dataset.stage ?? "";

          if (entry.isIntersecting && stages[stage] && !seen.has(stage)) {
            seen.add(stage);
            unlock(stages[stage]);
          }
        }
      },
      { rootMargin: "-45% 0px -50% 0px" },
    );

    document.querySelectorAll("[data-stage]").forEach((section) => observer.observe(section));

    const key = (event: KeyboardEvent) => {
      progress = event.key === secretCode[progress] ? progress + 1 : 0;

      if (progress === secretCode.length) {
        progress = 0;
        document.documentElement.classList.toggle("god-mode");
        unlock("God Mode");
      }
    };

    window.addEventListener("keydown", key);

    return () => {
      observer.disconnect();
      window.removeEventListener("keydown", key);
      timers.forEach(clearTimeout);
    };
  }, []);

  return (
    <ul className={styles.stack} aria-live="polite">
      {toasts.map((toast) => (
        <li key={toast.id} className={styles.toast}>
          <span className={styles.badge} aria-hidden="true">
            ★
          </span>
          <span>
            <small>ACHIEVEMENT UNLOCKED</small>
            {toast.title}
          </span>
        </li>
      ))}
    </ul>
  );
}
