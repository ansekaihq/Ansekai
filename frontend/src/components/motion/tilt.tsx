"use client";

import { useEffect, useRef, type ReactNode } from "react";

type TiltProps = {
  children: ReactNode;
  className?: string;
};

const maxDegrees = 5;
const followSpeed = 0.08;

// Leans softly toward the pointer and settles back when it leaves
export function Tilt({ children, className }: TiltProps) {
  const element = useRef<HTMLDivElement>(null);

  useEffect(() => {
    const node = element.current;

    if (!node || !window.matchMedia("(hover: hover) and (prefers-reduced-motion: no-preference)").matches) {
      return;
    }

    const target = { x: 0, y: 0 };
    const current = { x: 0, y: 0 };
    let frame = 0;

    const step = () => {
      current.x += (target.x - current.x) * followSpeed;
      current.y += (target.y - current.y) * followSpeed;

      node.style.transform = `perspective(1100px) rotateX(${current.y}deg) rotateY(${current.x}deg)`;

      // Nothing to draw once it has settled
      const settled = Math.abs(target.x - current.x) < 0.01 && Math.abs(target.y - current.y) < 0.01;
      frame = settled ? 0 : requestAnimationFrame(step);
    };

    const start = () => {
      frame = frame || requestAnimationFrame(step);
    };

    const move = (event: PointerEvent) => {
      const box = node.getBoundingClientRect();

      target.x = ((event.clientX - box.left) / box.width - 0.5) * maxDegrees * 2;
      target.y = ((event.clientY - box.top) / box.height - 0.5) * -maxDegrees * 2;
      start();
    };

    const leave = () => {
      target.x = 0;
      target.y = 0;
      start();
    };

    node.addEventListener("pointermove", move, { passive: true });
    node.addEventListener("pointerleave", leave);

    return () => {
      node.removeEventListener("pointermove", move);
      node.removeEventListener("pointerleave", leave);
      cancelAnimationFrame(frame);
    };
  }, []);

  return (
    <div ref={element} className={className}>
      {children}
    </div>
  );
}
