"use client";

import { useEffect, useRef } from "react";

import styles from "./backdrop.module.css";

const followSpeed = 0.045;

// One plum light that drifts after the pointer, it only moves with transforms so it stays smooth
export function Backdrop() {
  const glow = useRef<HTMLSpanElement>(null);

  useEffect(() => {
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      return;
    }

    const target = { x: 0, y: 0 };
    const current = { x: 0, y: 0 };
    let frame = 0;

    const move = (event: PointerEvent) => {
      target.x = event.clientX - window.innerWidth / 2;
      target.y = event.clientY - window.innerHeight / 2;
    };

    const step = () => {
      current.x += (target.x - current.x) * followSpeed;
      current.y += (target.y - current.y) * followSpeed;

      glow.current?.style.setProperty("transform", `translate3d(${current.x * 0.35}px, ${current.y * 0.35}px, 0)`);
      frame = requestAnimationFrame(step);
    };

    window.addEventListener("pointermove", move, { passive: true });
    frame = requestAnimationFrame(step);

    return () => {
      window.removeEventListener("pointermove", move);
      cancelAnimationFrame(frame);
    };
  }, []);

  return (
    <div className={styles.backdrop} aria-hidden="true">
      <span className={styles.base} />
      <span ref={glow} className={styles.glow} />
      <span className={styles.floor} />
    </div>
  );
}
