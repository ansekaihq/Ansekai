"use client";

import { usePathname, useRouter } from "next/navigation";
import { useEffect, useRef } from "react";

import { irisEvent, type IrisRequest } from "./iris-navigate";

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
  const pointer = useRef({ x: 0, y: 0 });

  useEffect(() => {
    // Spreads from a point, then runs the navigation under the ink
    const leave = (x: number, y: number, go: () => void) => {
      const node = iris.current;

      if (!node) {
        return;
      }

      // Sized to the farthest corner, so the far side of a wide screen is covered too
      const across = Math.max(x, window.innerWidth - x);
      const down = Math.max(y, window.innerHeight - y);
      const radius = Math.ceil(Math.hypot(across, down)) + 2;

      node.style.left = `${x - radius}px`;
      node.style.top = `${y - radius}px`;
      node.style.width = node.style.height = `${radius * 2}px`;
      node.dataset.state = "closing";
      closed.current = true;

      window.setTimeout(go, closeMs);

      // A page that never arrives must not leave the screen black
      stuck.current = window.setTimeout(() => {
        closed.current = false;
        delete node.dataset.state;
      }, stuckMs);
    };

    const reduced = () => window.matchMedia("(prefers-reduced-motion: reduce)").matches;

    const click = (event: MouseEvent) => {
      const link = (event.target as Element).closest?.("a");
      const href = link?.getAttribute("href");
      const plain = event.button === 0 && !event.metaKey && !event.ctrlKey && !event.shiftKey;

      // Tabs inside a page change in place, data-iris="off" marks them
      if (!href?.startsWith("/") || href.startsWith("/api") || !plain || closed.current || reduced() || link?.dataset.iris === "off") {
        return;
      }

      if (new URL(href, window.location.href).pathname === window.location.pathname) {
        return;
      }

      event.preventDefault();
      leave(event.clientX, event.clientY, () => router.push(href));
    };

    const request = (event: Event) => {
      const { href } = (event as CustomEvent<IrisRequest>).detail;

      const go = () => {
        router.replace(href);
        router.refresh();
      };

      if (closed.current || reduced()) {
        go();
      } else {
        leave(pointer.current.x || window.innerWidth / 2, pointer.current.y || window.innerHeight / 2, go);
      }
    };

    const press = (event: PointerEvent) => {
      pointer.current = { x: event.clientX, y: event.clientY };
    };

    document.addEventListener("click", click);
    document.addEventListener("pointerdown", press);
    window.addEventListener(irisEvent, request);

    return () => {
      document.removeEventListener("click", click);
      document.removeEventListener("pointerdown", press);
      window.removeEventListener(irisEvent, request);
    };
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
