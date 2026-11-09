"use client";

import { useEffect, useState } from "react";

import { dictionaries, isLanguage, type Dictionary } from "@/lib/i18n";

// A page that renders in the browser asks the server which language the site speaks, English until it answers
export function useWords(): Dictionary {
  const [language, setLanguage] = useState<keyof typeof dictionaries>("en");

  useEffect(() => {
    const controller = new AbortController();

    fetch("/api/site", { signal: controller.signal })
      .then((response) => (response.ok ? response.json() : null))
      .then((site: { language?: unknown } | null) => {
        if (site && isLanguage(site.language)) {
          setLanguage(site.language);
        }
      })
      .catch(() => {});

    return () => controller.abort();
  }, []);

  return dictionaries[language];
}
