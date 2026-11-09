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
            <svg className={styles.route} viewBox="0 0 400 300" fill="none">
              <path d="M40 250 C 110 250, 120 170, 190 170 S 290 70, 352 34" />
            </svg>
            <span className={styles.start} />
            <span className={styles.pin}>
              <i>?</i>
            </span>
          </div>

          <Image className={styles.character} src={character.src} width={character.width} height={character.height} alt="" priority />
        </div>
      </main>
    </div>
  );
}
