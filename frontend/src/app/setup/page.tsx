import type { Metadata } from "next";

import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { getSite } from "@/lib/site";

import styles from "../login/login.module.css";
import { SetupForm } from "./setup-form";

export const metadata: Metadata = {
  title: "Setup · Ansekai",
};

// The proxy only lets this machine in while the server isn't set up
export default function SetupPage() {
  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/setup" />
      </header>

      <main className={styles.main}>
        <Suspense>
          <Setup />
        </Suspense>
      </main>
    </div>
  );
}

async function Setup() {
  const site = await getSite();

  return <SetupForm needsToken={site.setupToken === true} />;
}
