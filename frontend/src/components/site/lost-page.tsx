import Image from "next/image";
import type { ReactNode } from "react";

import { Logo } from "@/components/logo";

import styles from "./lost-page.module.css";

type LostPageProps = {
  code: string;
  title: string;
  text: string;
  character: { src: string; width: number; height: number };
  children: ReactNode; // The ways out
};

// A page that stands where something was missing, the character steps out of a small map
export function LostPage({ code, title, text, character, children }: LostPageProps) {
  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/" />
      </header>

      <main className={styles.main}>
        <section className={styles.copy}>
          <p className={styles.code}>{code}</p>
          <h1 className={styles.title}>{title}</h1>
          <p className={styles.text}>{text}</p>
          <div className={styles.actions}>{children}</div>
        </section>

        <div className={styles.stage} aria-hidden="true">
          <div className={styles.map}>
            {/* A small map of a world, it stays at the edges so the character never hides it */}
            <svg className={styles.terrain} viewBox="0 0 400 400" preserveAspectRatio="xMidYMid slice">
              <defs>
                <pattern id="lost-grid" width="40" height="40" patternUnits="userSpaceOnUse">
                  <path className={styles.gridLine} d="M40 0H0V40" />
                </pattern>
              </defs>

              <rect width="400" height="400" fill="url(#lost-grid)" />
              <path className={styles.lake} d="M-20 40 C 30 10, 90 20, 110 60 S 90 140, 40 150 S -30 120, -20 40 Z" />
              <path className={styles.shore} d="M-20 40 C 30 10, 90 20, 110 60 S 90 140, 40 150 S -30 120, -20 40 Z" />
              <path className={styles.field} d="M-10 300 C 40 270, 110 280, 130 330 S 90 420, 20 410 S -40 330, -10 300 Z" />

              <g className={styles.trees}>
                <circle cx="30" cy="250" r="11" />
                <circle cx="52" cy="232" r="8" />
                <circle cx="22" cy="222" r="7" />
              </g>

            </svg>

          </div>

          <Image className={styles.character} src={character.src} width={character.width} height={character.height} alt="" priority />
        </div>
      </main>
    </div>
  );
}
