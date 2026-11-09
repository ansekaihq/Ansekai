import type { Metadata } from "next";
import Link from "next/link";
import { Suspense } from "react";

import { LostPage } from "@/components/site/lost-page";
import styles from "@/components/site/lost-page.module.css";
import { dictionaries, type Dictionary } from "@/lib/i18n";
import { getSite } from "@/lib/site";

export const metadata: Metadata = {
  title: "Page not found · Anteiku",
};

function Lost({ words }: { words: Dictionary["lost"] }) {
  return (
    <LostPage code="404" title={words.notFoundTitle} text={words.notFoundText} character={{ src: "/characters/adventure.webp", width: 720, height: 900 }}>
      <Link className="button" href="/">
        {words.home}
      </Link>
      <Link className={styles.quiet} href="/dashboard">
        {words.panel}
      </Link>
    </LostPage>
  );
}

async function InLanguage() {
  const site = await getSite();

  return <Lost words={dictionaries[site.language].lost} />;
}

export default function NotFound() {
  return (
    <Suspense fallback={<Lost words={dictionaries.en.lost} />}>
      <InLanguage />
    </Suspense>
  );
}
