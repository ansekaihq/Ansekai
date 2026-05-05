import type { Metadata } from "next";
import Image from "next/image";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { getCurrentUser } from "@/lib/auth";

import styles from "./dashboard.module.css";
import { SignOutButton } from "./sign-out-button";

export const metadata: Metadata = {
  title: "Dashboard · Anteiku",
};

async function Welcome() {
  const user = await getCurrentUser();

  if (!user) {
    redirect("/login");
  }

  return (
    <section className={styles.welcome}>
      <Image className={styles.guide} src="/characters/mage.webp" width={626} height={808} alt="" priority />

      <div>
        <h1 className={styles.title}>Welcome</h1>
        <p className={styles.name}>{user.displayName}</p>
        <p className={styles.email}>{user.email}</p>
      </div>
    </section>
  );
}

export default function DashboardPage() {
  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/dashboard" />
        <SignOutButton />
      </header>

      <main className={styles.main}>
        <Suspense fallback={<section className={styles.welcome} />}>
          <Welcome />
        </Suspense>
      </main>
    </div>
  );
}
