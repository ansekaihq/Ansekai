import type { Metadata } from "next";
import Link from "next/link";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { getCurrentUser, getOAuthRequest } from "@/lib/auth";
import { dictionaries } from "@/lib/i18n";
import { getSite } from "@/lib/site";

import styles from "./connect.module.css";
import { ConsentForm } from "./consent-form";

export const metadata: Metadata = {
  title: "Connect an app · Ansekai",
  robots: { index: false },
};

// A program sent its user here from /oauth/authorize, the user decides what it may do
async function Consent({ searchParams }: { searchParams: Promise<{ request?: string; error?: string }> }) {
  const words = dictionaries[(await getSite()).language].connect;
  const { request, error } = await searchParams;

  if (error || !request) {
    return <Problem title={words.errorTitle} text={words.errorText} home={words.home} />;
  }

  if (!(await getCurrentUser())) {
    redirect(`/login?next=${encodeURIComponent(`/connect?request=${request}`)}`);
  }

  const detail = await getOAuthRequest(request);

  if (!detail) {
    return <Problem title={words.expiredTitle} text={words.expiredText} home={words.home} />;
  }

  return <ConsentForm request={request} detail={detail} words={words} />;
}

function Problem({ title, text, home }: { title: string; text: string; home: string }) {
  return (
    <section className={styles.card}>
      <h1 className={styles.title}>{title}</h1>
      <p className={styles.lead}>{text}</p>
      <Link className={styles.quiet} href="/dashboard">
        {home}
      </Link>
    </section>
  );
}

export default function ConnectPage({ searchParams }: PageProps<"/connect">) {
  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/" />
      </header>

      <main className={styles.main}>
        <Suspense fallback={<div className={styles.card} />}>
          <Consent searchParams={searchParams as Promise<{ request?: string; error?: string }>} />
        </Suspense>
      </main>
    </div>
  );
}
