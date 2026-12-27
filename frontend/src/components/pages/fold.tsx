"use client";

import { useRef, type MouseEvent, type ReactNode } from "react";

import styles from "./fold.module.css";

const slow = { duration: 420, easing: "cubic-bezier(0.22, 1, 0.36, 1)" };

/** Something long that opens and closes with a movement. Without scripts it is a plain details element and works all the same. */
export function Fold({ id, head, children }: { id: string; head: ReactNode; children: ReactNode }) {
  const box = useRef<HTMLDetailsElement>(null);
  const running = useRef<Animation | null>(null);

  function turn(event: MouseEvent) {
    const node = box.current;

    if (!node || window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      return;
    }

    event.preventDefault();

    // A second click on the way goes back from where it is
    const opening = !node.open || node.dataset.closing === "true";
    const from = node.offsetHeight;

    running.current?.cancel();
    node.dataset.closing = String(!opening);
    node.open = true;

    const to = opening ? node.offsetHeight : (node.firstElementChild as HTMLElement).offsetHeight;
    const animation = node.animate({ height: [`${from}px`, `${to}px`] }, slow);

    running.current = animation;
    animation.onfinish = () => {
      node.open = opening;
      node.dataset.closing = "false";
    };
  }

  return (
    <details ref={box} className={styles.fold} id={id}>
      <summary onClick={turn}>
        {head}
        <svg viewBox="0 0 24 24" aria-hidden="true">
          <path d="M6 9.5l6 6 6-6" />
        </svg>
      </summary>
      <div className={styles.inside}>{children}</div>
    </details>
  );
}
