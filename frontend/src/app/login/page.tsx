import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { Reveal } from "@/components/motion/reveal";
import { getCurrentUser } from "@/lib/auth";

import { AuthForm } from "./auth-form";
import styles from "./login.module.css";

export const metadata: Metadata = {
  title: "Load game · Anteiku",
};

// Someone with a valid session has nothing to do here
async function LeaveIfSignedIn() {
  if (await getCurrentUser()) {
    redirect("/dashboard");
  }

  return null;
}

export default function LoginPage() {
  return (
    <div className={styles.page}>
      <Suspense fallback={null}>
        <LeaveIfSignedIn />
      </Suspense>

      <header className={styles.header}>
        <Logo href="/" />
      </header>

      <main className={styles.main}>
        <Reveal className={styles.reveal}>
          <Suspense fallback={<div className={`${styles.card} pixel-box`} />}>
            <AuthForm />
          </Suspense>
        </Reveal>
      </main>

      <footer className={styles.tip}>
        TIP: Servers don&apos;t get tired. You do. Save often.
      </footer>
    </div>
  );
}
