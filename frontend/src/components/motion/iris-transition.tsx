"use client";

import { usePathname, useRouter } from "next/navigation";
import { useEffect, useRef } from "react";

import styles from "./iris-transition.module.css";

const closeMs = 520;
const openMs = 620;

// Pages end the way old cartoons and platformers did: a circle closes on the spot you clicked
export function IrisTransition() {
  const iris = useRef<HTMLDivElement>(null);
  const pathname = usePathname();
  const router = useRouter();
  const closed = useRef(false);

  useEffect(() => {
    const click = (event: MouseEvent) => {
      const node = iris.current;
      const link = (event.target as Element).closest?.("a");
      const href = link?.getAttribute("href");
      const plain = event.button === 0 && !event.metaKey && !event.ctrlKey && !event.shiftKey;

      if (!node || !href?.startsWith("/") || href.startsWith("/api") || !plain || href === window.location.pathname) {
        return;
      }

      if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
        return;
      }

      event.preventDefault();

      node.style.left = `${event.clientX}px`;
      node.style.top = `${event.clientY}px`;
      node.dataset.state = "closing";
      closed.current = true;

      window.setTimeout(() => router.push(href), closeMs);
    };

    document.addEventListener("click", click);

    return () => document.removeEventListener("click", click);
  }, [router]);

  useEffect(() => {
    const node = iris.current;

    if (!closed.current || !node) {
      return;
    }

    closed.current = false;
    node.dataset.state = "opening";

    const done = window.setTimeout(() => delete node.dataset.state, openMs);

    return () => window.clearTimeout(done);
  }, [pathname]);

  return <div ref={iris} className={styles.iris} aria-hidden="true" />;
}
