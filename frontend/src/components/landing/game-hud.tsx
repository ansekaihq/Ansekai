"use client";

import { useEffect, useRef, useState, type ReactNode } from "react";

import { Logo } from "@/components/logo";

import styles from "./game-hud.module.css";

type GameHudProps = {
  action: ReactNode;
};

// The page is the level: scrolling fills the XP bar, every section is a stage
export function GameHud({ action }: GameHudProps) {
  const bar = useRef<HTMLSpanElement>(null);
  const coinsLabel = useRef<HTMLSpanElement>(null);
  const [stage, setStage] = useState("TITLE");
  const [level, setLevel] = useState(1);

  useEffect(() => {
    let frame = 0;

    const update = () => {
      frame = 0;

      const height = document.documentElement.scrollHeight - window.innerHeight;
      const progress = height > 0 ? Math.min(window.scrollY / height, 1) : 0;

      bar.current?.style.setProperty("transform", `scaleX(${progress})`);

      if (coinsLabel.current) {
        coinsLabel.current.textContent = String(Math.floor(progress * 999)).padStart(3, "0");
      }
    };

    const schedule = () => {
      frame = frame || requestAnimationFrame(update);
    };

    const sections = Array.from(document.querySelectorAll<HTMLElement>("[data-stage]"));

    const observer = new IntersectionObserver(
      (entries) => {
        for (const entry of entries) {
          if (entry.isIntersecting) {
            setStage((entry.target as HTMLElement).dataset.stage ?? "");
            setLevel(sections.indexOf(entry.target as HTMLElement) + 1);
          }
        }
      },
      { rootMargin: "-45% 0px -50% 0px" },
    );

    sections.forEach((section) => observer.observe(section));
    window.addEventListener("scroll", schedule, { passive: true });
    update();

    return () => {
      observer.disconnect();
      window.removeEventListener("scroll", schedule);
      cancelAnimationFrame(frame);
    };
  }, []);

  return (
    <header className={styles.hud}>
      <Logo href="/" />

      <div className={styles.status}>
        <span className={styles.stage}>
          LV {String(level).padStart(2, "0")} <b>{stage}</b>
        </span>
        <span className={styles.track} aria-hidden="true">
          <span ref={bar} className={styles.bar} />
        </span>
      </div>

      <span className={styles.coins} aria-hidden="true">
        <i /> x<span ref={coinsLabel}>000</span>
      </span>

      <div className={styles.action}>{action}</div>
    </header>
  );
}
