import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { getCurrentUser } from "@/lib/auth";
import { dictionaries } from "@/lib/i18n";
import { safeReturn } from "@/lib/return-to";
import { getSite } from "@/lib/site";
import { pictureAlt } from "@/lib/site-data";

import { AuthForm } from "./auth-form";
import styles from "./login.module.css";

export const metadata: Metadata = {
  title: "Sign in · Ansekai",
};

// Someone with a valid session has nothing to do here, or goes on to the program that sent them
async function LeaveIfSignedIn({ searchParams }: { searchParams: Promise<{ next?: string }> }) {
  if (await getCurrentUser()) {
    redirect(safeReturn((await searchParams).next) ?? "/dashboard");
  }

  return null;
}

// The words and the open doors come from the settings of this server
async function Form() {
  const site = await getSite();

  return <AuthForm words={dictionaries[site.language].login} mascot={pictureAlt[site.language].dragon} signUpOpen={site.signUp} preRegistration={Boolean(site.preRegistration)} />;
}

export default function LoginPage({ searchParams }: PageProps<"/login">) {
  return (
    <div className={styles.page}>
      <Suspense fallback={null}>
        <LeaveIfSignedIn searchParams={searchParams as Promise<{ next?: string }>} />
      </Suspense>

      <header className={styles.header}>
        <Logo href="/" />
      </header>

      <main className={styles.main}>
        <Suspense fallback={<div className={styles.card} />}>
          <Form />
        </Suspense>
      </main>
    </div>
  );
}
