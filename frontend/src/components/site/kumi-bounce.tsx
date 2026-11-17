"use client";

import { useEffect, useRef, useState } from "react";

import styles from "./kumi-preview.module.css";

// The room of the graph above, played in the browser: balls fall, bounce off the floor, the walls and each other, then fall again
// It only runs while it can be seen, someone who asked for less motion sees the balls resting

type Ball = { x: number; y: number; vx: number; vy: number; r: number; color: string };

const width = 916;
const shortest = 84; // The room grows with its card, never below this
const gravity = 700;
const bounce = 0.72;
const colors = ["#5b4bff", "#ff6b81", "#3fb67a", "#f2994a", "#3b8fd8", "#d65b97", "#8a63e8"];

function drop(): Ball[] {
  return colors.map((color, index) => ({
    x: 80 + index * 118 + Math.random() * 40,
    y: -10 - Math.random() * 70,
    vx: (Math.random() - 0.5) * 160,
    vy: 0,
    r: 6 + Math.random() * 4,
    color,
  }));
}

function resting(floor: number): Ball[] {
  return colors.map((color, index) => ({ x: 100 + index * 118, y: floor - 8, vx: 0, vy: 0, r: 8, color }));
}

function step(balls: Ball[], seconds: number, floor: number) {
  for (const ball of balls) {
    ball.vy += gravity * seconds;
    ball.x += ball.vx * seconds;
    ball.y += ball.vy * seconds;

    if (ball.y + ball.r > floor) {
      ball.y = floor - ball.r;
      ball.vy = -ball.vy * bounce;
      ball.vx *= 0.985;
    }

    if (ball.x - ball.r < 8 || ball.x + ball.r > width - 8) {
      ball.x = Math.min(Math.max(ball.x, 8 + ball.r), width - 8 - ball.r);
      ball.vx = -ball.vx * bounce;
    }
  }

  // Two balls that touch push apart along the line between them and swap what they carry on it
  for (let i = 0; i < balls.length; i++) {
    for (let j = i + 1; j < balls.length; j++) {
      const a = balls[i]!;
      const b = balls[j]!;
      const dx = b.x - a.x;
      const dy = b.y - a.y;
      const distance = Math.hypot(dx, dy) || 1;
      const overlap = a.r + b.r - distance;

      if (overlap > 0) {
        const nx = dx / distance;
        const ny = dy / distance;
        const push = (a.vx - b.vx) * nx + (a.vy - b.vy) * ny;

        a.x -= (nx * overlap) / 2;
        a.y -= (ny * overlap) / 2;
        b.x += (nx * overlap) / 2;
        b.y += (ny * overlap) / 2;

        if (push > 0) {
          const impulse = push * (1 + bounce) * 0.5;

          a.vx -= impulse * nx;
          a.vy -= impulse * ny;
          b.vx += impulse * nx;
          b.vy += impulse * ny;
        }
      }
    }
  }
}

export function KumiBounce({ label }: { label: string }) {
  const host = useRef<SVGSVGElement>(null);
  const [height, setHeight] = useState(shortest);
  const floor = useRef(shortest - 10);
  const [balls, setBalls] = useState<Ball[]>(() => resting(shortest - 10));

  // The room is as tall as the card leaves it, in the units of its width
  useEffect(() => {
    const element = host.current?.parentElement;

    if (!element) {
      return;
    }

    const watcher = new ResizeObserver(() => {
      const box = element.getBoundingClientRect();
      const next = Math.max(shortest, Math.round((width * box.height) / Math.max(box.width, 1)));

      floor.current = next - 10;
      setHeight(next);
      setBalls((current) => current.map((ball) => ({ ...ball, y: Math.min(ball.y, next - 10 - ball.r) })));
    });

    watcher.observe(element);

    return () => watcher.disconnect();
  }, []);

  useEffect(() => {
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches || !host.current) {
      return;
    }

    let world = drop();
    let frame = 0;
    let last = 0;
    let calm = 0;
    let visible = false;

    const tick = (time: number) => {
      const seconds = Math.min((time - last) / 1000, 1 / 30);

      last = time;

      // Fixed steps like a room at 120 ticks, so the bounces look the same on every screen
      for (let left = seconds; left > 0; left -= 1 / 120) {
        step(world, Math.min(left, 1 / 120), floor.current);
      }

      const moving = world.some((ball) => Math.abs(ball.vy) > 25 || Math.abs(ball.vx) > 12);

      calm = moving ? 0 : calm + seconds;

      if (calm > 1.2) {
        world = drop();
        calm = 0;
      }

      setBalls(world.map((ball) => ({ ...ball })));

      if (visible) {
        frame = requestAnimationFrame(tick);
      }
    };

    const watcher = new IntersectionObserver(([entry]) => {
      visible = entry?.isIntersecting ?? false;
      cancelAnimationFrame(frame);

      if (visible) {
        last = performance.now();
        frame = requestAnimationFrame(tick);
      }
    });

    watcher.observe(host.current);

    return () => {
      watcher.disconnect();
      cancelAnimationFrame(frame);
    };
  }, []);

  return (
    <svg ref={host} className={styles.stage} viewBox={`0 0 ${width} ${height}`} role="img" aria-label={label}>
      <line x1="8" x2={width - 8} y1={height - 10} y2={height - 10} stroke="#d9d3c7" strokeWidth="2.5" strokeLinecap="round" />
      {balls.map((ball, index) => (
        <g key={index}>
          <ellipse cx={ball.x} cy={height - 7} rx={ball.r * Math.max(0.35, 1 - (height - 10 - ball.y) / 160)} ry="2" fill="rgba(23, 21, 31, 0.08)" />
          <circle cx={ball.x} cy={ball.y} r={ball.r} fill={ball.color} />
          <circle cx={ball.x - ball.r * 0.35} cy={ball.y - ball.r * 0.35} r={ball.r * 0.28} fill="rgba(255, 255, 255, 0.45)" />
        </g>
      ))}
    </svg>
  );
}
