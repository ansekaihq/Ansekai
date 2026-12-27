import Link from "next/link";
import type { ReactNode } from "react";

import { Logo } from "@/components/logo";
import { dictionaries, type Language } from "@/lib/i18n";
import { legalPaths, type LegalDocument } from "@/lib/legal";
import { groupNames, pageGroups, pages } from "@/lib/pages";

import styles from "./page-links.module.css";

const names = {
  en: { line: "An open source backend for multiplayer games.", site: "Ansekai", docs: "Docs", pricing: "Pricing", start: "Get started" },
  tr: { line: "Çok oyunculu oyunlar için açık kaynak backend.", site: "Ansekai", docs: "Dokümanlar", pricing: "Fiyatlar", start: "Başla" },
} satisfies Record<Language, Record<string, string>>;

type PageLinksProps = {
  language?: Language;
  current?: string;
  docs?: string; // The address of the docs, empty leaves them out
  pricing?: boolean;
  legalLanguage?: Language; // The legal pages follow the visitor unless it is named
  children?: ReactNode; // Small print of the page itself
};

// The foot of the landing and of every page of lib/pages, which has no index page: this is the way to them. One list a column, each as wide as its longest name
export function PageLinks({ language = "en", current, docs, pricing = true, legalLanguage, children }: PageLinksProps) {
  const words = names[language];

  return (
    <footer className={styles.foot}>
      <div className={styles.top}>
        <div className={styles.brand}>
          <Logo href="/" />
          <p>{words.line}</p>
        </div>

        <nav className={styles.groups} aria-label={pageGroups.map((group) => groupNames[language][group]).join(", ")}>
          <div>
            <h2>{words.site}</h2>
            <ul>
              <li>
                <Link href="/login">{words.start}</Link>
              </li>
              {docs && (
                <li>
                  <a href={docs}>{words.docs}</a>
                </li>
              )}
              {pricing && (
                <li>
                  <Link href="/#pricing">{words.pricing}</Link>
                </li>
              )}
            </ul>
          </div>

          {pageGroups.map((group) => (
            <div key={group}>
              <h2>{groupNames[language][group]}</h2>
              <ul>
                {pages
                  .filter((page) => page.group === group)
                  .map((page) => (
                    <li key={page.path}>
                      <Link href={page.path} hrefLang="en" aria-current={page.path === current ? "page" : undefined}>
                        {page.label}
                      </Link>
                    </li>
                  ))}
              </ul>
            </div>
          ))}
        </nav>
      </div>

      <div className={styles.bottom}>
        {/* The terms, the privacy and the refunds, Paddle looks for them before it sells for the site */}
        <nav aria-label="Legal">
          {(Object.keys(legalPaths) as LegalDocument[]).map((document) => (
            <Link key={document} href={legalLanguage ? `${legalPaths[document]}?lang=${legalLanguage}` : legalPaths[document]}>
              {dictionaries[language].login.legalNames[document]}
            </Link>
          ))}
        </nav>
        {children}
      </div>
    </footer>
  );
}
