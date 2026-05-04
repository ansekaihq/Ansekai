"use client";

import { usePathname, useRouter } from "next/navigation";
import { useEffect, useRef } from "react";

import styles from "./iris-transition.module.css";

const closeMs = 480;
const openMs = 560;
const stuckMs = 8000;

// Ink spreads from the spot you clicked and drains away over the next page
export function IrisTransition() {
  const iris = useRef<HTMLDivElement>(null);
  const pathname = usePathname();
  const router = useRouter();
  const closed = useRef(false);
  const stuck = useRef(0);

  useEffect(() => {
    const click = (event: MouseEvent) => {
      const node = iris.current;
      const link = (event.target as Element).closest?.("a");
      const href = link?.getAttribute("href");
      const plain = event.button === 0 && !event.metaKey && !event.ctrlKey && !event.shiftKey;

      if (!node || !href?.startsWith("/") || href.startsWith("/api") || !plain || closed.current) {
        return;
      }

      const target = new URL(href, window.location.href).pathname;

      // Sections of the panel change in place, only leaving a page gets the ink
      if (target === window.location.pathname || (target.startsWith("/dashboard") && window.location.pathname.startsWith("/dashboard"))) {
        return;
      }

      if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
        return;
      }

      event.preventDefault();

      // Sized to the farthest corner, so the far side of a wide screen is covered too
      const across = Math.max(event.clientX, window.innerWidth - event.clientX);
      const down = Math.max(event.clientY, window.innerHeight - event.clientY);
      const radius = Math.ceil(Math.hypot(across, down)) + 2;

      node.style.left = `${event.clientX - radius}px`;
      node.style.top = `${event.clientY - radius}px`;
      node.style.width = node.style.height = `${radius * 2}px`;
      node.dataset.state = "closing";
      closed.current = true;

      window.setTimeout(() => router.push(href), closeMs);

      // A page that never arrives must not leave the screen black
      stuck.current = window.setTimeout(() => {
        closed.current = false;
        delete node.dataset.state;
      }, stuckMs);
    };

    document.addEventListener("click", click);

    return () => document.removeEventListener("click", click);
  }, [router]);

  useEffect(() => {
    const node = iris.current;

    if (!closed.current || !node) {
      return;
    }

    window.clearTimeout(stuck.current);
    closed.current = false;
    node.dataset.state = "opening";

    window.setTimeout(() => {
      if (node.dataset.state === "opening") {
        delete node.dataset.state;
      }
    }, openMs);
  }, [pathname]);

  return <div ref={iris} className={styles.iris} aria-hidden="true" />;
}
