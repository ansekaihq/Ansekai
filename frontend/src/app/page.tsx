import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Backdrop } from "@/components/backdrop";
import { Logo } from "@/components/logo";
import { getCurrentUser } from "@/lib/auth";

import styles from "./home.module.css";
import { SignOutButton } from "./sign-out-button";

async function Welcome() {
  const user = await getCurrentUser();

  if (!user) {
    redirect("/login");
  }

  return (
    <section className={`${styles.card} glass`}>
      <h1 className={styles.title}>Welcome</h1>
      <p className={styles.name}>{user.displayName}</p>
      <p className={styles.email}>{user.email}</p>
    </section>
  );
}

export default function HomePage() {
  return (
    <div className={styles.page}>
      <Backdrop />

      <header className={`${styles.header} glass`}>
        <Logo />
        <SignOutButton />
      </header>

      <main className={styles.main}>
        <Suspense fallback={<section className={`${styles.card} glass`} />}>
          <Welcome />
        </Suspense>
      </main>
    </div>
  );
}
