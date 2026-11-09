"use client";

import Link from "next/link";

import { LostPage } from "@/components/site/lost-page";
import { useWords } from "@/components/site/use-language";
import styles from "@/components/site/lost-page.module.css";

import "./globals.css";

// The root layout itself failed, so this page brings its own document
export default function GlobalError({ retry }: { error: unknown; retry: () => void }) {
  const words = useWords().lost;

  return (
    <html lang="en">
      <body>
        <title>Something went wrong · Anteiku</title>

        <LostPage
          code="Oops"
          title={words.errorTitle}
          text={words.errorText}
          character={{ src: "/characters/empty.webp", width: 709, height: 900 }}
        >
          <button className="button" type="button" onClick={() => retry()}>
            {words.retry}
          </button>
          <Link className={styles.quiet} href="/">
            {words.home}
          </Link>
        </LostPage>
      </body>
    </html>
  );
}
