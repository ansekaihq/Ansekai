"use client";

import { useRef, type PointerEvent, type ReactNode } from "react";

import styles from "./tilt-card.module.css";

type TiltCardProps = {
  children: ReactNode;
  className?: string;
};

const maxDegrees = 7;

// Tilts like a foil trading card, the shine follows the pointer across it
export function TiltCard({ children, className = "" }: TiltCardProps) {
  const card = useRef<HTMLDivElement>(null);

  function move(event: PointerEvent<HTMLDivElement>) {
    const node = card.current;

    if (!node || event.pointerType === "touch") {
      return;
    }

    const box = node.getBoundingClientRect();
    const x = (event.clientX - box.left) / box.width;
    const y = (event.clientY - box.top) / box.height;

    node.style.setProperty("--tilt-x", `${(0.5 - y) * maxDegrees * 2}deg`);
    node.style.setProperty("--tilt-y", `${(x - 0.5) * maxDegrees * 2}deg`);
    node.style.setProperty("--shine-x", `${x * 100}%`);
    node.style.setProperty("--shine-y", `${y * 100}%`);
    node.style.setProperty("--shine", "1");
  }

  function leave() {
    const node = card.current;

    node?.style.setProperty("--tilt-x", "0deg");
    node?.style.setProperty("--tilt-y", "0deg");
    node?.style.setProperty("--shine", "0");
  }

  return (
    <div ref={card} data-hop className={`${styles.card} ${className}`} onPointerMove={move} onPointerLeave={leave}>
      {children}
      <span className={styles.shine} aria-hidden="true" />
    </div>
  );
}
