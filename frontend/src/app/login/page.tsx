import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Backdrop } from "@/components/backdrop";
import { Logo } from "@/components/logo";
import { getCurrentUser } from "@/lib/auth";

import { AuthForm } from "./auth-form";
import styles from "./login.module.css";

export const metadata: Metadata = {
  title: "Sign in · Anteiku",
};

const highlights = [
  { title: "Every game", text: "One panel for all your titles" },
  { title: "Your team", text: "Invite people to each game" },
  { title: "Live", text: "See your servers as they run" },
];

// Someone with a valid session has nothing to do here
async function LeaveIfSignedIn() {
  if (await getCurrentUser()) {
    redirect("/");
  }

  return null;
}

export default function LoginPage() {
  return (
    <div className={styles.page}>
      <Backdrop />

      <Suspense fallback={null}>
        <LeaveIfSignedIn />
      </Suspense>

      <section className={styles.intro}>
        <Logo />

        <h1 className={styles.headline}>
          Run every game
          <br />
          from one place.
        </h1>

        <ul className={styles.highlights}>
          {highlights.map((highlight) => (
            <li key={highlight.title} className={`${styles.highlight} glass`}>
              <strong>{highlight.title}</strong>
              <span>{highlight.text}</span>
            </li>
          ))}
        </ul>
      </section>

      <main className={styles.panel}>
        <Suspense fallback={<div className={`${styles.card} glass`} />}>
          <AuthForm />
        </Suspense>
      </main>
    </div>
  );
}
