"use client";

import Lenis from "lenis";
import { useEffect } from "react";

// Wheel steps become one soft movement, section links glide the same way
export function SmoothScroll() {
  useEffect(() => {
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      return;
    }

    const lenis = new Lenis({ lerp: 0.085, anchors: { offset: -90 } });
    let frame = 0;

    const step = (time: number) => {
      lenis.raf(time);
      frame = requestAnimationFrame(step);
    };

    frame = requestAnimationFrame(step);

    return () => {
      cancelAnimationFrame(frame);
      lenis.destroy();
    };
  }, []);

  return null;
}
