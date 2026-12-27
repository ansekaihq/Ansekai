"use client";

import { useEffect, useRef, useState, type CSSProperties, type KeyboardEvent, type PointerEvent, type ReactNode } from "react";

import styles from "./slider.module.css";

type Side = { name: string; picture: ReactNode };

const least = 10; // No side goes away entirely, in percent of the width

/** Pictures of two or three sides in one frame. A handle between two of them gives the one more room and the other less. */
export function Slider({ sides, label }: { sides: Side[]; label: string }) {
  const [cuts, setCuts] = useState(() => sides.slice(1).map((_, index) => (100 / sides.length) * (index + 1)));
  const frame = useRef<HTMLDivElement>(null);
  const held = useRef<number | null>(null);
  const touched = useRef(false);

  function move(index: number, to: number) {
    setCuts((now) => {
      const from = (now[index - 1] ?? 0) + least;
      const until = (now[index + 1] ?? 100) - least;

      return now.map((cut, place) => (place === index ? Math.min(until, Math.max(from, to)) : cut));
    });
  }

  function at(event: PointerEvent) {
    const box = (frame.current as HTMLDivElement).getBoundingClientRect();

    return ((event.clientX - box.left) / box.width) * 100;
  }

  // Anywhere on the pictures, the handle that is closest comes along
  function take(event: PointerEvent) {
    if (event.button !== 0) {
      return;
    }

    const place = at(event);

    held.current = cuts.reduce((best, cut, index) => (Math.abs(cut - place) < Math.abs(cuts[best] - place) ? index : best), 0);
    touched.current = true;
    frame.current?.setPointerCapture(event.pointerId);
    move(held.current, place);
  }

  function step(event: KeyboardEvent, index: number) {
    const by = { ArrowLeft: -4, ArrowDown: -4, ArrowRight: 4, ArrowUp: 4, Home: -100, End: 100 }[event.key];

    if (by !== undefined) {
      event.preventDefault();
      touched.current = true;
      move(index, cuts[index] + by);
    }
  }

  // The first time it comes into sight the handles move a little, so one sees that they can
  useEffect(() => {
    const node = frame.current;

    if (!node || window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      return;
    }

    const start = sides.slice(1).map((_, index) => (100 / sides.length) * (index + 1));
    let picture = 0;
    const seen = new IntersectionObserver(
      ([entry]) => {
        if (!entry.isIntersecting) {
          return;
        }

        seen.disconnect();

        const began = performance.now();
        const swing = (now: number) => {
          const time = Math.min(1, (now - began) / 1700);

          if (touched.current) {
            return;
          }

          setCuts(start.map((cut) => cut + Math.sin(time * Math.PI * 2) * 7 * (1 - time * 0.4)));

          if (time < 1) {
            picture = requestAnimationFrame(swing);
          } else {
            setCuts(start);
          }
        };

        picture = requestAnimationFrame(swing);
      },
      { threshold: 0.6 },
    );

    seen.observe(node);

    return () => {
      seen.disconnect();
      cancelAnimationFrame(picture);
    };
  }, [sides]);

  return (
    <div
      ref={frame}
      className={styles.slider}
      role="group"
      aria-label={label}
      onPointerDown={take}
      onPointerMove={(event) => held.current !== null && move(held.current, at(event))}
      onPointerUp={() => (held.current = null)}
      onPointerCancel={() => (held.current = null)}
    >
      {sides.map(({ name, picture }, index) => {
        const from = cuts[index - 1] ?? 0;
        const to = cuts[index] ?? 100;

        return (
          <div key={name} className={styles.side} data-narrow={to - from < 22} style={{ "--from": `${from}%`, "--to": `${to}%` } as CSSProperties}>
            {picture}
            <b data-place={index === 0 ? "start" : index === sides.length - 1 ? "end" : "middle"}>{name}</b>
          </div>
        );
      })}

      {cuts.map((cut, index) => (
        <div
          key={index}
          className={styles.handle}
          style={{ left: `${cut}%` }}
          role="slider"
          tabIndex={0}
          aria-label={`${sides[index].name}, ${sides[index + 1].name}`}
          aria-valuemin={least}
          aria-valuemax={100 - least}
          aria-valuenow={Math.round(cut)}
          onKeyDown={(event) => step(event, index)}
        >
          <svg viewBox="0 0 24 24" aria-hidden="true">
            <path d="M9 6l-5 6 5 6M15 6l5 6-5 6" />
          </svg>
        </div>
      ))}
    </div>
  );
}
