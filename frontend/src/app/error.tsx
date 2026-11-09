"use client";

import Link from "next/link";

import { LostPage } from "@/components/site/lost-page";
import styles from "@/components/site/lost-page.module.css";

export default function Error({ retry }: { error: unknown; retry: () => void }) {
  return (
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
  );
}
