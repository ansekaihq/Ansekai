"use client";

import Link from "next/link";
import { useEffect, useRef, useState } from "react";

import styles from "./continue-screen.module.css";

const startCount = 9;

type ContinueScreenProps = {
  href: string;
};

// The countdown only runs while it is on screen, and it never does anything cruel at zero
export function ContinueScreen({ href }: ContinueScreenProps) {
  const element = useRef<HTMLElement>(null);
  const [count, setCount] = useState(startCount);
  const [visible, setVisible] = useState(false);

  useEffect(() => {
    const observer = new IntersectionObserver(([entry]) => setVisible(entry.isIntersecting), { threshold: 0.5 });

    if (element.current) {
      observer.observe(element.current);
    }

    return () => observer.disconnect();
  }, []);

  useEffect(() => {
    if (!visible) {
      return;
    }

    const timer = setInterval(() => setCount((value) => (value > 0 ? value - 1 : startCount)), 1000);

    return () => clearInterval(timer);
  }, [visible]);

  return (
    <section ref={element} data-stage="CONTINUE?" className={styles.screen}>
      <p className={styles.line}>YOUR GAME IS WAITING</p>
      <h2 className={styles.title}>CONTINUE?</h2>
      <p key={count} className={styles.count} aria-hidden="true">
        {count}
      </p>
      <Link className="button" href={href}>
        PRESS START
      </Link>
    </section>
  );
}
