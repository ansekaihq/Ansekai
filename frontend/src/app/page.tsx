import Link from "next/link";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { Reveal } from "@/components/motion/reveal";
import { Tilt } from "@/components/motion/tilt";
import { getCurrentUser } from "@/lib/auth";

import styles from "./landing.module.css";

const features = [
  {
    title: "Every game in one panel",
    text: "One account, as many games as you ship. Move between them without new logins or new tools.",
  },
  {
    title: "Built for your whole team",
    text: "Studios aren't one person. Accounts are made for many people working on many games.",
  },
  {
    title: "A network engine of its own",
    text: "The backend runs on Kagune, our C++ engine on Linux io_uring, made to carry heavy real time traffic.",
  },
];

const steps = [
  { title: "Create your account", text: "Sign up with email or Google in a few seconds." },
  { title: "Add your game", text: "Every game gets its own space in the panel." },
  { title: "Run it live", text: "Watch and manage your backend from the browser." },
];

const previewGames = [
  { name: "Project Alpha", state: "Live" },
  { name: "Project Beta", state: "Testing" },
  { name: "Project Gamma", state: "Draft" },
];

// The session is only known at request time, so these stream into the static page
async function HeaderActions() {
  if (await getCurrentUser()) {
    return (
      <Link className={styles.primarySmall} href="/dashboard">
        Open dashboard
      </Link>
    );
  }

  return (
    <>
      <Link className={styles.quiet} href="/login">
        Sign in
      </Link>
      <Link className={styles.primarySmall} href="/login">
        Get started
      </Link>
    </>
  );
}

async function HeroAction() {
  const user = await getCurrentUser();

  return (
    <Link className={styles.primary} href={user ? "/dashboard" : "/login"}>
      {user ? "Open dashboard" : "Get started"}
    </Link>
  );
}

export default function LandingPage() {
  return (
    <div className={styles.page}>
      <header className={`${styles.header} glass`}>
        <Logo href="/" />

        <nav className={styles.links} aria-label="Page sections">
          <a href="#features">Features</a>
          <a href="#how">How it works</a>
        </nav>

        <div className={styles.actions}>
          <Suspense
            fallback={
              <Link className={styles.primarySmall} href="/login">
                Get started
              </Link>
            }
          >
            <HeaderActions />
          </Suspense>
        </div>
      </header>

      <main>
        <section className={styles.hero}>
          <div className={styles.heroText}>
            <Reveal>
              <h1 className={styles.headline}>
                The backend panel
                <br />
                for all your games.
              </h1>
            </Reveal>

            <Reveal delay={120}>
              <p className={styles.lead}>
                Anteiku brings your games, your team and your servers into one calm place, on an engine built for
                real time traffic.
              </p>
            </Reveal>

            <Reveal delay={240} className={styles.heroActions}>
              <Suspense
                fallback={
                  <Link className={styles.primary} href="/login">
                    Get started
                  </Link>
                }
              >
                <HeroAction />
              </Suspense>

              <a className={styles.secondary} href="#features">
                See what it does
              </a>
            </Reveal>
          </div>

          <Reveal delay={200} className={styles.preview}>
            <div aria-hidden="true">
              <Tilt className={`${styles.previewCard} glass`}>
                <p className={styles.previewTitle}>Your games</p>

                <ul className={styles.previewList}>
                  {previewGames.map((game) => (
                    <li key={game.name}>
                      <span className={styles.previewIcon} />
                      {game.name}
                      <span className={styles.previewState}>{game.state}</span>
                    </li>
                  ))}
                </ul>
              </Tilt>

              <div className={`${styles.previewChip} glass`}>
                <span className={styles.previewDot} />
                Servers healthy
              </div>
            </div>
          </Reveal>
        </section>

        <section className={styles.section} id="features">
          <Reveal>
            <h2 className={styles.sectionTitle}>One home for your live games</h2>
          </Reveal>

          <ul className={styles.grid}>
            {features.map((feature, index) => (
              <li key={feature.title}>
                <Reveal delay={index * 110} className={`${styles.card} glass-still`}>
                  <h3>{feature.title}</h3>
                  <p>{feature.text}</p>
                </Reveal>
              </li>
            ))}
          </ul>
        </section>

        <section className={styles.section} id="how">
          <Reveal>
            <h2 className={styles.sectionTitle}>How it works</h2>
          </Reveal>

          <ol className={styles.grid}>
            {steps.map((step, index) => (
              <li key={step.title}>
                <Reveal delay={index * 110} className={`${styles.card} glass-still`}>
                  <span className={styles.stepNumber}>{index + 1}</span>
                  <h3>{step.title}</h3>
                  <p>{step.text}</p>
                </Reveal>
              </li>
            ))}
          </ol>
        </section>

        <Reveal>
          <section className={`${styles.closing} glass-still`}>
            <h2>Ready to bring your games together?</h2>

            <Link className={styles.primary} href="/login">
              Get started
            </Link>
          </section>
        </Reveal>
      </main>

      <footer className={styles.footer}>
        <span>Anteiku</span>
      </footer>
    </div>
  );
}
