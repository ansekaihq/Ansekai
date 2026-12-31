import type { Metadata } from "next";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { dictionaries, isLanguage } from "@/lib/i18n";
import { getPaymentLink, getSite } from "@/lib/site";

import { PayForm } from "./pay-form";
import styles from "./pay.module.css";

type Asked = { _ptxn?: string | string[]; payment?: string | string[]; lang?: string | string[] };

// A link is for the one who got it by mail
export const metadata: Metadata = {
  title: "Payment · Ansekai",
  robots: { index: false, follow: false },
};

// The first of two values under one name, whatever somebody typed
const one = (value: string | string[] | undefined) => (Array.isArray(value) ? value[0] : value) ?? "";

// Paddle puts ?_ptxn=txn_... behind the address in its mails. The page keeps it as ?payment=, so the script of Paddle doesn't open it by itself
async function Payment({ searchParams }: { searchParams: Promise<Asked> }) {
  const [asked, site] = await Promise.all([searchParams, getSite()]);
  const id = one(asked._ptxn) || one(asked.payment);
  const lang = one(asked.lang);
  const language = isLanguage(lang) ? lang : site.language;

  return <PayForm id={id} link={await getPaymentLink(id)} words={dictionaries[language].pay} names={dictionaries[language].login.legalNames} language={language} email={site.legal?.email ?? ""} />;
}

/** Pays one transaction of Paddle, for whoever got its link by mail. Nobody has to sign in here. */
export default function PayPage({ searchParams }: PageProps<"/pay">) {
  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/" />
      </header>

      <main className={styles.main}>
        <Suspense fallback={<div className={styles.card} />}>
          <Payment searchParams={searchParams as Promise<Asked>} />
        </Suspense>
      </main>
    </div>
  );
}
