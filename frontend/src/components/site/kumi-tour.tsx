"use client";

import { useState, type ReactNode } from "react";

import styles from "./kumi-tour.module.css";

type Point = { title: string; text: string };

// The points of Kumi beside the graph, the one that is picked lights its part of the graph and stays until another is picked
export function KumiTour({ title, text, points, children }: { title: string; text: string; points: Point[]; children: ReactNode }) {
  const [step, setStep] = useState(0);

  return (
    <section id="kumi" className={styles.section} data-kumi-step={step}>
      <div className={styles.copy}>
        <h2 className={styles.title}>{title}</h2>
        <p className={styles.text}>{text}</p>

        <ol className={styles.points}>
          {points.map((point, index) => (
            <li key={index} className={index === step ? styles.current : ""}>
              <button type="button" aria-expanded={index === step} onClick={() => setStep(index)}>
                {point.title}
              </button>
              <div className={styles.more}>
                <p>{point.text}</p>
              </div>
            </li>
          ))}
        </ol>
      </div>

      <div className={styles.stage}>{children}</div>
    </section>
  );
}
