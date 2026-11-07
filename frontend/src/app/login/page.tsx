import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { getCurrentUser } from "@/lib/auth";

import { AuthForm } from "./auth-form";
import styles from "./login.module.css";

export const metadata: Metadata = {
  title: "Sign in · Anteiku",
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
        <Suspense fallback={<div className={styles.card} />}>
          <AuthForm />
        </Suspense>
      </main>
    </div>
  );
}
