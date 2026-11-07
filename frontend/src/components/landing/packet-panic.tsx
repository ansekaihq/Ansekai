"use client";

import { useEffect, useRef, useState } from "react";

import styles from "./packet-panic.module.css";

const width = 320;
const height = 150;
const paddleWidth = 44;
const paddleY = height - 14;
const startLives = 3;
const scoreKey = "anteiku.packet-panic.best";

type Drop = {
  x: number;
  y: number;
  speed: number;
  spike: boolean;
};

function readBest() {
  try {
    return Number(window.localStorage.getItem(scoreKey)) || 0;
  } catch {
    return 0;
  }
}

function saveBest(score: number) {
  try {
    window.localStorage.setItem(scoreKey, String(score));
  } catch {
    // Private windows can refuse storage, the game plays the same
  }
}

// Original little arcade game: catch packets with the server, let lag spikes fall
export function PacketPanic() {
  const canvas = useRef<HTMLCanvasElement>(null);
  const [playing, setPlaying] = useState(false);
  const started = useRef(false);

  useEffect(() => {
    const node = canvas.current;
    const context = node?.getContext("2d");

    if (!node || !context) {
      return;
    }

    const paint = context;
    const reduced = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

    let drops: Drop[] = [];
    let paddle = width / 2;
    let target = width / 2;
    let score = 0;
    let lives = startLives;
    let best = readBest();
    let spawn = 0;
    let frame = 0;
    let last = 0;
    let visible = true;
    let flash = 0;
    const keys = { left: false, right: false };

    function reset() {
      drops = [];
      score = 0;
      lives = startLives;
    }

    function addDrop() {
      drops.push({
        x: 8 + Math.random() * (width - 16),
        y: -6,
        speed: 42 + Math.random() * 34 + Math.min(score, 60),
        spike: Math.random() < 0.3,
      });
    }

    // The attract mode plays by itself until someone takes over, like a cabinet in an arcade
    function autoplay() {
      const packet = drops
        .filter((drop) => !drop.spike)
        .reduce<Drop | null>((lowest, drop) => (!lowest || drop.y > lowest.y ? drop : lowest), null);

      target = packet ? packet.x : width / 2;
    }

    function update(delta: number) {
      spawn -= delta;

      if (spawn <= 0) {
        addDrop();
        spawn = Math.max(0.28, 0.8 - score * 0.006);
      }

      if (!started.current) {
        autoplay();
      }

      if (keys.left) {
        target -= 190 * delta;
      }

      if (keys.right) {
        target += 190 * delta;
      }

      target = Math.min(width - paddleWidth / 2, Math.max(paddleWidth / 2, target));
      paddle += (target - paddle) * Math.min(1, delta * (started.current ? 18 : 6));
      flash = Math.max(0, flash - delta * 4);

      for (const drop of drops) {
        drop.y += drop.speed * delta;

        const caught = drop.y >= paddleY - 4 && drop.y <= paddleY + 6 && Math.abs(drop.x - paddle) < paddleWidth / 2 + 3;

        if (caught) {
          drop.y = height + 10;

          if (drop.spike) {
            lives -= 1;
            flash = 1;
          } else {
            score += 10;
          }
        }
      }

      drops = drops.filter((drop) => drop.y < height + 6);

      if (lives <= 0) {
        if (started.current && score > best) {
          best = score;
          saveBest(best);
        }

        reset();
      }
    }

    function text(value: string, x: number, y: number, align: CanvasTextAlign = "left") {
      paint.textAlign = align;
      paint.fillText(value, x, y);
    }

    function draw() {
      paint.fillStyle = flash > 0 ? "#3a1512" : "#12100e";
      paint.fillRect(0, 0, width, height);

      // The floor grid scrolls slowly, it makes a flat screen feel like a place
      paint.fillStyle = "#26211b";
      const shift = Math.floor(last / 90) % 16;

      for (let x = -shift; x < width; x += 16) {
        paint.fillRect(x, 0, 1, height);
      }

      for (const drop of drops) {
        paint.fillStyle = drop.spike ? "#ff4d3d" : "#efe6d2";
        const x = Math.round(drop.x);
        const y = Math.round(drop.y);

        if (drop.spike) {
          paint.fillRect(x - 1, y - 4, 3, 8);
          paint.fillRect(x - 4, y - 1, 9, 3);
        } else {
          paint.fillRect(x - 3, y - 3, 7, 7);
        }
      }

      paint.fillStyle = "#ffcf33";
      paint.fillRect(Math.round(paddle - paddleWidth / 2), paddleY, paddleWidth, 6);
      paint.fillRect(Math.round(paddle - 10), paddleY + 6, 20, 3);

      paint.font = "8px monospace";
      paint.fillStyle = "#efe6d2";
      text(`SCORE ${String(score).padStart(5, "0")}`, 6, 10);
      text(`BEST ${String(best).padStart(5, "0")}`, width / 2, 10, "center");
      text("♥".repeat(Math.max(lives, 0)), width - 6, 10, "right");
    }

    function step(time: number) {
      const delta = Math.min((time - last) / 1000, 0.05);
      last = time;

      update(delta);
      draw();

      frame = visible ? requestAnimationFrame(step) : 0;
    }

    function start() {
      if (!frame && !reduced) {
        last = performance.now();
        frame = requestAnimationFrame(step);
      }
    }

    const observer = new IntersectionObserver(([entry]) => {
      visible = entry.isIntersecting;

      if (visible) {
        start();
      }
    });

    const pointer = (event: PointerEvent) => {
      const box = node.getBoundingClientRect();

      target = ((event.clientX - box.left) / box.width) * width;

      if (!started.current) {
        started.current = true;
        setPlaying(true);
        reset();
      }
    };

    const key = (down: boolean) => (event: KeyboardEvent) => {
      if (event.key === "ArrowLeft" || event.key === "ArrowRight") {
        event.preventDefault();
        keys[event.key === "ArrowLeft" ? "left" : "right"] = down;

        if (!started.current) {
          started.current = true;
          setPlaying(true);
          reset();
        }
      }
    };

    const keyDown = key(true);
    const keyUp = key(false);

    observer.observe(node);
    node.addEventListener("pointermove", pointer, { passive: true });
    node.addEventListener("pointerdown", pointer, { passive: true });
    node.addEventListener("keydown", keyDown);
    node.addEventListener("keyup", keyUp);

    addDrop();
    draw();
    start();

    return () => {
      observer.disconnect();
      cancelAnimationFrame(frame);
      node.removeEventListener("pointermove", pointer);
      node.removeEventListener("pointerdown", pointer);
      node.removeEventListener("keydown", keyDown);
      node.removeEventListener("keyup", keyUp);
    };
  }, []);

  return (
    <div className={styles.cabinet}>
      <canvas
        ref={canvas}
        className={styles.screen}
        width={width}
        height={height}
        tabIndex={0}
        aria-label="Packet Panic, a small game. Move with the mouse or the arrow keys, catch white packets and avoid red lag spikes."
      />
      <span className={styles.scan} aria-hidden="true" />
      <p className={styles.help}>
        {playing ? "CATCH PACKETS. DODGE LAG SPIKES." : "ATTRACT MODE — MOVE OR TAP HERE TO PLAY"}
      </p>
    </div>
  );
}
