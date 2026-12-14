import type { Metadata } from "next";
import { Suspense } from "react";

import { LostPage, type Way } from "@/components/site/lost-page";
import { dictionaries, type Dictionary } from "@/lib/i18n";
import { getSite } from "@/lib/site";

export const metadata: Metadata = {
  title: "Page not found · Ansekai",
};

function Lost({ words, docsUrl }: { words: Dictionary["lost"]; docsUrl?: string }) {
  const ways: Way[] = [
    { title: words.home, text: words.homeText, icon: "home", tone: "brand", href: "/" },
    { title: words.panel, text: words.panelText, icon: "panel", tone: "green", href: "/dashboard" },
    ...(docsUrl ? [{ title: words.docs, text: words.docsText, icon: "docs", tone: "pink", href: docsUrl } as Way] : []),
  ];

  return <LostPage code={words.notFoundCode} title={words.notFoundTitle} text={words.notFoundText} ways={ways} go={words.go} />;
}

async function InLanguage() {
  const site = await getSite();

  return <Lost words={dictionaries[site.language].lost} docsUrl={site.docsUrl} />;
}

export default function NotFound() {
  return (
    <Suspense fallback={<Lost words={dictionaries.en.lost} />}>
      <InLanguage />
    </Suspense>
  );
}
