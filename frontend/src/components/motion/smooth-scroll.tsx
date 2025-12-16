"use client";

import Lenis from "lenis";
import { usePathname } from "next/navigation";
import { useEffect, useRef } from "react";

// Wheel steps become one soft movement, section links glide the same way
export function SmoothScroll() {
  const pathname = usePathname();
  const smooth = useRef<Lenis | null>(null);

  useEffect(() => {
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      return;
    }

    // A code block, a log or an editor that scrolls on its own takes the wheel first, the page goes on when it reaches its end
    const lenis = new Lenis({ lerp: 0.085, anchors: { offset: -90 }, allowNestedScroll: true });
    let frame = 0;

    const step = (time: number) => {
      lenis.raf(time);
      frame = requestAnimationFrame(step);
    };

    smooth.current = lenis;
    frame = requestAnimationFrame(step);

    return () => {
      cancelAnimationFrame(frame);
      lenis.destroy();
      smooth.current = null;
    };
  }, []);

  // A new page starts at the top, the old position must not carry over
  useEffect(() => {
    smooth.current?.resize();
    smooth.current?.scrollTo(0, { immediate: true, force: true });
  }, [pathname]);

  return null;
}
