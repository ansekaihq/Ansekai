"use client";

import { useState, type ReactNode } from "react";

import styles from "./kumi-tour.module.css";

type Point = { title: string; text: string };

// The words on top, the points as tabs over a window of the editor: the picked one lights its part of the graph and says why under the tabs
export function KumiTour({ title, text, points, children }: { title: string; text: string; points: Point[]; children: ReactNode }) {
  const [step, setStep] = useState(0);

  return (
    <section id="kumi" className={styles.section} data-kumi-step={step}>
      <div className={styles.copy}>
        <h2 className={styles.title}>{title}</h2>
        <p className={styles.text}>{text}</p>
      </div>

      <div className={styles.tabs} role="tablist" aria-label={title}>
        {points.map((point, index) => (
          <button key={index} type="button" role="tab" aria-selected={index === step} onClick={() => setStep(index)}>
            <span className={styles.number}>{String(index + 1).padStart(2, "0")}</span>
            {point.title}
          </button>
        ))}
      </div>

      <p className={styles.point} role="tabpanel" aria-live="polite">
        {points[step]?.text}
      </p>

      <div className={styles.stage}>{children}</div>
    </section>
  );
}
