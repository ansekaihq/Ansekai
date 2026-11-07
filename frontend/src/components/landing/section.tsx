import type { ReactNode } from "react";

import { Reveal } from "@/components/motion/reveal";

import styles from "./section.module.css";

type SectionProps = {
  id: string;
  stage: string;
  eyebrow: string;
  title: string;
  intro?: string;
  paper?: boolean;
  demo?: boolean;
  children: ReactNode;
};

// Dark sections are screens, paper sections are pages of the instruction booklet
export function Section({ id, stage, eyebrow, title, intro, paper = false, demo = true, children }: SectionProps) {
  return (
    <section id={id} data-stage={stage} className={`${styles.section} ${paper ? styles.paper : styles.screen}`}>
      <div className={styles.inner}>
        <Reveal className={styles.head}>
          <p className={styles.eyebrow}>
            {eyebrow}
            {demo && <span className={styles.demo}>DEMO DATA</span>}
          </p>
          <h2 className={styles.title}>{title}</h2>
          {intro && <p className={styles.intro}>{intro}</p>}
        </Reveal>

        {children}
      </div>
    </section>
  );
}
