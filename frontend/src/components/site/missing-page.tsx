"use client";

import { LostPage } from "@/components/site/lost-page";
import { useSite } from "@/components/site/use-language";

// What a missing page shows. It asks for the language and the docs in the browser: the 404 belongs to every route, and one that asked on
// the server would keep the pages of lib/pages from being built into plain HTML
export function MissingPage() {
  const { words, docsUrl } = useSite();
  const lost = words.lost;

  return (
    <LostPage
      code={lost.notFoundCode}
      title={lost.notFoundTitle}
      text={lost.notFoundText}
      go={lost.go}
      ways={[
        { title: lost.home, text: lost.homeText, icon: "home", tone: "brand", href: "/" },
        { title: lost.panel, text: lost.panelText, icon: "panel", tone: "green", href: "/dashboard" },
        ...(docsUrl ? [{ title: lost.docs, text: lost.docsText, icon: "docs", tone: "pink", href: docsUrl } as const] : []),
      ]}
    />
  );
}
