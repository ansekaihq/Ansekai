"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import { useWords } from "@/components/site/use-language";

import styles from "./cookie-notice.module.css";

const seenKey = "ansekai-cookie-notice";

// The site only sets the cookies it needs to sign people in, so this tells and doesn't ask, once per browser
export function CookieNotice() {
  const words = useWords().cookies;
  const [open, setOpen] = useState(false);

  useEffect(() => {
    let seen = false;

    try {
      seen = localStorage.getItem(seenKey) === "1";
    } catch {}

    // Shown after the page settles so it never moves the first paint
    const wait = window.setTimeout(() => setOpen(!seen), seen ? 0 : 1200);

    return () => window.clearTimeout(wait);
  }, []);

  function close() {
    setOpen(false);

    try {
      localStorage.setItem(seenKey, "1");
    } catch {}
  }

  if (!open) {
    return null;
  }

  return (
    <div className={styles.notice} role="region" aria-label={words.more}>
      <p>
        {words.text} <Link href="/privacy">{words.more}</Link>
      </p>
      <button type="button" onClick={close}>
        {words.ok}
      </button>
    </div>
  );
}
