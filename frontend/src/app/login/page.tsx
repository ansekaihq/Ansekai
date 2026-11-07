import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { Reveal } from "@/components/motion/reveal";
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

      <section className={styles.intro}>
        <Logo href="/" />

        <Reveal>
          <h1 className={styles.headline}>
            Run every game
            <br />
            from one place.
          </h1>
        </Reveal>

        <ul className={styles.highlights}>
          {highlights.map((highlight, index) => (
            <li key={highlight.title}>
              <Reveal delay={120 + index * 100} className={`${styles.highlight} glass-still`}>
                <strong>{highlight.title}</strong>
                <span>{highlight.text}</span>
              </Reveal>
            </li>
          ))}
        </ul>
      </section>

      <main className={styles.panel}>
        <Reveal delay={100} className={styles.formReveal}>
          <Suspense fallback={<div className={`${styles.card} glass`} />}>
            <AuthForm />
          </Suspense>
        </Reveal>
      </main>
    </div>
  );
}
