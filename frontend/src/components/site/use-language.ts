"use client";

import { useEffect, useState } from "react";

import { dictionaries, isLanguage, type Dictionary, type Language } from "@/lib/i18n";

// A page that renders in the browser asks the server which language the site speaks and where its docs are, English and no docs until it answers
export function useSite(): { words: Dictionary; docsUrl: string } {
  const [site, setSite] = useState<{ language: Language; docsUrl: string }>({ language: "en", docsUrl: "" });

  useEffect(() => {
    const controller = new AbortController();

    fetch("/api/site", { signal: controller.signal })
      .then((response) => (response.ok ? response.json() : null))
      .then((answer: { language?: unknown; docsUrl?: unknown } | null) => {
        if (answer) {
          setSite({ language: isLanguage(answer.language) ? answer.language : "en", docsUrl: typeof answer.docsUrl === "string" ? answer.docsUrl : "" });
        }
      })
      .catch(() => {});

    return () => controller.abort();
  }, []);

  return { words: dictionaries[site.language], docsUrl: site.docsUrl };
}

export function useWords(): Dictionary {
  return useSite().words;
}
