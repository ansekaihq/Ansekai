import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { Reveal } from "@/components/motion/reveal";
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
    <section className={`${styles.card} pixel-box`}>
      <p className={styles.level}>LV 01 — NEW PLAYER</p>
      <h1 className={styles.title}>Welcome</h1>
      <p className={styles.name}>{user.displayName}</p>
      <p className={styles.email}>{user.email}</p>

      <div className={styles.xp} aria-hidden="true">
        <span />
      </div>
      <p className={styles.quest}>NEXT QUEST: Register your first game</p>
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
        <Reveal className={styles.reveal}>
          <Suspense fallback={<section className={`${styles.card} pixel-box`} />}>
            <Welcome />
          </Suspense>
        </Reveal>
      </main>
    </div>
  );
}
