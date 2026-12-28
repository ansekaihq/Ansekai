"use client";

import Link from "next/link";
import { useRef, useState, type CSSProperties, type ReactNode } from "react";

import { scenePicture, type JamScene } from "@/lib/jam-scenes";

import styles from "./strips.module.css";

export type Strip = {
  id: string;
  name: string;
  scene: JamScene;
  line: string; // Below the name while it is closed
  label: string; // All of it in one sentence, for a screen reader
  href: string;
  sheet: ReactNode; // What stands on the white sheet of the open one, only spans: it lies in a link
};

// Places beside each other as strips, one of them is open. The pointer or the keyboard opens another one, a click follows its link.
// A finger can't point first, so its first tap opens and the next one leads there
export function Strips({ strips, small = false }: { strips: Strip[]; small?: boolean }) {
  const [open, setOpen] = useState(0);
  const finger = useRef(false);

  return (
    <ul className={styles.strips} data-small={small} style={{ "--count": strips.length } as CSSProperties}>
      {strips.map(({ id, name, scene, line, label, href, sheet }, index) => (
        <li key={id} data-open={open === index} style={{ "--deep": scene.deep, "--sky": scene.sky } as CSSProperties}>
          <Link
            href={href}
            aria-label={label}
            onPointerEnter={(event) => event.pointerType === "mouse" && setOpen(index)}
            onPointerDown={(event) => {
              finger.current = event.pointerType !== "mouse";
            }}
            onFocus={() => !finger.current && setOpen(index)}
            onClick={(event) => {
              if (finger.current && open !== index) {
                event.preventDefault();
                setOpen(index);
              }
            }}
          >
            {/* eslint-disable-next-line @next/next/no-img-element -- It comes in its sizes already */}
            <img
              className={styles.place}
              src={scenePicture(scene, "-small")}
              srcSet={`${scenePicture(scene, "-small")} 1280w, ${scenePicture(scene)} 2400w`}
              sizes={strips.length === 1 ? "min(100vw, 80rem)" : "(max-width: 820px) 100vw, 56rem"}
              style={{ objectPosition: `${scene.middle}% 70%` }}
              alt=""
              width={2400}
              height={1347}
              loading="lazy"
              decoding="async"
            />

            <span className={styles.spine} aria-hidden="true">
              <b>{name}</b>
              <span>{line}</span>
            </span>

            <span className={styles.sheet} aria-hidden="true">
              {sheet}
            </span>
          </Link>
        </li>
      ))}
    </ul>
  );
}
