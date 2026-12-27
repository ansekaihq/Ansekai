"use client";

import Lenis from "lenis";
import { usePathname } from "next/navigation";
import { useEffect, useRef } from "react";

// The nav of the landing floats over the top of a section
const sectionOffset = -90;

// Wheel steps become one soft movement, section links glide the same way
export function SmoothScroll() {
  const pathname = usePathname();
  const smooth = useRef<Lenis | null>(null);

  useEffect(() => {
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      return;
    }

    // A code block, a log or an editor that scrolls on its own takes the wheel first, the page goes on when it reaches its end
    const lenis = new Lenis({ lerp: 0.085, anchors: { offset: sectionOffset }, allowNestedScroll: true });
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

  // A new page starts at the top, the old position must not carry over. An address with a section, like /#pricing, starts at that section:
  // the landing streams in after the page changed, so this waits for it
  useEffect(() => {
    smooth.current?.resize();
    smooth.current?.scrollTo(0, { immediate: true, force: true });

    const id = window.location.hash.slice(1);

    const go = () => {
      const section = id ? document.getElementById(id) : null;

      // The page before stays in the document for a while, hidden
      if (!section?.getClientRects().length) {
        return false;
      }

      if (smooth.current) {
        smooth.current.resize();
        smooth.current.scrollTo(section, { immediate: true, force: true, offset: sectionOffset });
      } else {
        section.scrollIntoView();
      }

      return true;
    };

    if (!id || go()) {
      return;
    }

    const arrival = new MutationObserver(() => {
      if (go()) {
        arrival.disconnect();
      }
    });
    const giveUp = window.setTimeout(() => arrival.disconnect(), 5000);

    arrival.observe(document.body, { childList: true, subtree: true, attributes: true, attributeFilter: ["hidden", "style"] });

    return () => {
      window.clearTimeout(giveUp);
      arrival.disconnect();
    };
  }, [pathname]);

  return null;
}
