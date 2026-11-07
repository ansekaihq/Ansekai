"use client";

import { useRef, useState } from "react";

import { bossMoves, playerMoves } from "@/lib/demo-data";

import styles from "./boss-fight.module.css";

const bossHealth = 100;
const logSize = 5;

export function BossFight() {
  const [health, setHealth] = useState(bossHealth);
  const [log, setLog] = useState(["LAUNCH DAY appeared!"]);
  const [hit, setHit] = useState(0);
  const turn = useRef(0);

  const defeated = health <= 0;

  function attack() {
    const move = playerMoves[turn.current % playerMoves.length];
    const answer = bossMoves[turn.current % bossMoves.length];
    const next = Math.max(0, health - move.damage);

    turn.current += 1;

    setHealth(next);
    setHit((count) => count + 1);
    setLog((lines) =>
      [
        ...lines,
        `KAGUNE used ${move.name}! -${move.damage} HP`,
        next > 0 ? `${answer.text} Blocked.` : "LAUNCH DAY was defeated! Servers stayed up.",
      ].slice(-logSize),
    );
  }

  function restart() {
    turn.current = 0;
    setHealth(bossHealth);
    setLog(["LAUNCH DAY appeared again!"]);
  }

  return (
    <div className={styles.arena}>
      <div className={styles.field}>
        <div className={styles.health}>
          <p>
            <span>LAUNCH DAY</span>
            <span>LV 99</span>
          </p>
          <span className={styles.track}>
            <i style={{ transform: `scaleX(${health / bossHealth})` }} />
          </span>
        </div>

        <div key={hit} className={`${styles.boss} ${hit > 0 ? styles.shake : ""} ${defeated ? styles.gone : ""}`} aria-hidden="true">
          <span className={styles.sprite} />
        </div>
      </div>

      <div className={`${styles.panel} pixel-box`}>
        <ol className={styles.log} aria-live="polite">
          {log.map((line, index) => (
            <li key={`${hit}-${index}`}>{line}</li>
          ))}
        </ol>

        {defeated ? (
          <button className="button" type="button" onClick={restart}>
            REMATCH
          </button>
        ) : (
          <button className="button" type="button" onClick={attack}>
            ATTACK
          </button>
        )}

        <p className={styles.note}>
          The 1.84M requests and 4M packets a second are real Kagune runs, on one 16 core machine over loopback.
        </p>
      </div>
    </div>
  );
}
