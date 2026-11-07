"use client";

import { useEffect, useRef, useState } from "react";

import { ParticleStage } from "./particle-stage";

import styles from "./scroll-world.module.css";

const stops = [
  { title: "Players arrive", text: "Logins, invites and reconnects from every game land in one queue." },
  { title: "The match gets made", text: "Skill, region and party size sort them into fair rooms." },
  { title: "Your world goes live", text: "Every room starts on a nearby server and stays there until the round ends." },
];

const cuts = [0.2, 0.6]; // Where the shapes turn into the next one

const clamp = (value: number) => Math.min(Math.max(value, 0), 1);

// The field stays pinned while the page scrolls past it
export function ScrollWorld() {
  const track = useRef<HTMLElement>(null);
  const progress = useRef(0);
  const [stop, setStop] = useState(0);

  useEffect(() => {
    function measure() {
      const node = track.current;

      if (!node) {
        return;
      }

      const box = node.getBoundingClientRect();
      const room = Math.max(box.height - window.innerHeight, 1);
      const passed = clamp(-box.top / room);

      // The page itself turns dark on the way in and back on the way out, so nothing has an edge
      const arriving = 1 - clamp((box.top / window.innerHeight - 0.02) / 0.53);
      const leaving = 1 - clamp((box.bottom / window.innerHeight - 0.3) / 0.7);

      node.style.setProperty("--dark", String(arriving * (1 - leaving)));
      progress.current = passed;
      setStop(cuts.filter((cut) => passed >= cut).length);
    }

    measure();
    window.addEventListener("scroll", measure, { passive: true });
    window.addEventListener("resize", measure);

    return () => {
      window.removeEventListener("scroll", measure);
      window.removeEventListener("resize", measure);
    };
  }, []);

  return (
    <section ref={track} className={styles.track}>
      <div className={styles.backdrop} aria-hidden="true" />

      <div className={styles.pin}>
        <div className={styles.field}>
          <ParticleStage progress={progress} />
        </div>

        <ol className={styles.stops}>
          {stops.map((item, index) => (
            <li key={item.title} className={index === stop ? styles.current : ""}>
              <h2>{item.title}</h2>
              <p>{item.text}</p>
            </li>
          ))}
        </ol>
      </div>
    </section>
  );
}
