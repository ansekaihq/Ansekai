"use client";

import Link from "next/link";

import { LostPage } from "@/components/site/lost-page";
import styles from "@/components/site/lost-page.module.css";

import "./globals.css";

// The root layout itself failed, so this page brings its own document
export default function GlobalError({ retry }: { error: unknown; retry: () => void }) {
  return (
    <html lang="en">
      <body>
        <title>Something went wrong · Anteiku</title>

        <LostPage
          code="Oops"
          title="Something broke on our side"
          text="The page couldn't load this time. Trying again usually works, your games and data are safe."
          character={{ src: "/characters/empty.webp", width: 709, height: 900 }}
        >
          <button className="button" type="button" onClick={() => retry()}>
            Try again
          </button>
          <Link className={styles.quiet} href="/">
            Back to home
          </Link>
        </LostPage>
      </body>
    </html>
  );
}
