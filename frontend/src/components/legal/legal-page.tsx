import type { Metadata } from "next";
import Link from "next/link";
import { notFound } from "next/navigation";

import { Logo } from "@/components/logo";
import type { Language } from "@/lib/i18n";
import { legalPaths, legalText, legalVersion, type LegalDocument } from "@/lib/legal";
import { getSite, siteOrigin } from "@/lib/site";

import styles from "./legal-page.module.css";

const names: Record<Language, Record<LegalDocument, string>> = {
  en: { terms: "Terms of Service", privacy: "Privacy Policy", refunds: "Refund Policy" },
  tr: { terms: "Kullanım Şartları", privacy: "Gizlilik Politikası", refunds: "İade Politikası" },
};

const updated: Record<Language, string> = { en: "Last updated", tr: "Son güncelleme" };

// The title and the first lines of a legal page in a search result, and where its other language is
export async function legalMetadata(document: LegalDocument, asked?: string): Promise<Metadata> {
  const [site, origin] = await Promise.all([getSite(), siteOrigin()]);
  const language: Language = asked === "en" || asked === "tr" ? asked : site.language;
  const other: Language = site.language === "tr" ? "en" : "tr";
  const text = legalText(language, document, site.legal ?? {}, new URL(origin).host);
  const path = legalPaths[document];
  const own = language === site.language ? path : `${path}?lang=${language}`;

  return {
    metadataBase: new URL(origin),
    title: `${names[language][document]} · Ansekai`,
    description: text.lead,
    alternates: { canonical: own, languages: { [site.language]: path, [other]: `${path}?lang=${other}`, "x-default": path } },
    openGraph: { type: "article", url: own, siteName: "Ansekai", title: names[language][document], description: text.lead, locale: language === "tr" ? "tr_TR" : "en_US" },
  };
}

// A legal page of this site in its language, ?lang= picks the other one; who sells comes from the admin side
export async function LegalPage({ document, asked }: { document: LegalDocument; asked?: string }) {
  const site = await getSite();

  // A node has no site and its pages are missing
  if (site.role === "node") {
    notFound();
  }

  const language: Language = asked === "en" || asked === "tr" ? asked : site.language;
  const host = new URL(await siteOrigin()).host;
  const text = legalText(language, document, site.legal ?? {}, host);
  const day = new Date(`${legalVersion}T00:00:00Z`).toLocaleDateString(language === "tr" ? "tr-TR" : "en-GB", { day: "numeric", month: "long", year: "numeric", timeZone: "UTC" });

  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/" />
        <nav className={styles.languages} aria-label="Language">
          <Link href={`${legalPaths[document]}?lang=en`} aria-current={language === "en" ? "page" : undefined}>
            English
          </Link>
          <Link href={`${legalPaths[document]}?lang=tr`} aria-current={language === "tr" ? "page" : undefined}>
            Türkçe
          </Link>
        </nav>
      </header>

      <main className={styles.main}>
        <article className={styles.card}>
          <h1>{text.title}</h1>
          <p className={styles.updated}>
            {updated[language]}: {day}
          </p>
          <p className={styles.lead}>{text.lead}</p>

          {text.sections.map((section) => (
            <section key={section.heading}>
              <h2>{section.heading}</h2>
              {section.paragraphs.map((paragraph) => (
                <p key={paragraph}>{paragraph}</p>
              ))}
            </section>
          ))}
        </article>

        <nav className={styles.others} aria-label={language === "tr" ? "Diğer metinler" : "Other documents"}>
          {(Object.keys(legalPaths) as LegalDocument[]).map((other) => (
            <Link key={other} href={`${legalPaths[other]}?lang=${language}`} aria-current={other === document ? "page" : undefined}>
              {names[language][other]}
            </Link>
          ))}
        </nav>
      </main>
    </div>
  );
}
