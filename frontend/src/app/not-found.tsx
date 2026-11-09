import type { Metadata } from "next";
import Link from "next/link";

import { LostPage } from "@/components/site/lost-page";
import styles from "@/components/site/lost-page.module.css";

export const metadata: Metadata = {
  title: "Page not found · Anteiku",
};

export default function NotFound() {
  return (
    <LostPage
      code="404"
      title="This page isn't on the map"
      text="The address may be old or mistyped, or the page moved. Everything else is right where you left it."
      character={{ src: "/characters/adventure.webp", width: 720, height: 900 }}
    >
      <Link className="button" href="/">
        Back to home
      </Link>
      <Link className={styles.quiet} href="/dashboard">
        Open the panel
      </Link>
    </LostPage>
  );
}
