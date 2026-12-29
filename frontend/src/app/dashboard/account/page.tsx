import type { Metadata } from "next";
import Link from "next/link";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { SpendLimit } from "@/components/billing/spend-limit";
import { Notifications } from "@/components/notifications/notifications";
import { getBilling, getCurrentUser, getGames } from "@/lib/auth";
import { jamNames } from "@/lib/jams";
import { siteOrigin } from "@/lib/site";
import { plans } from "@/lib/site-data";

import styles from "./account.module.css";
import { ConnectedApps } from "./connected-apps";
import { EmailCard } from "./email-card";
import { ProfileCard } from "./profile-card";
import { TelegramCard } from "./telegram-card";

export const metadata: Metadata = {
  title: "Account · Ansekai",
};

async function Account() {
  const user = await getCurrentUser();

  if (!user) {
    redirect("/login");
  }

  // Only once somebody is signed in: without an account the list of games is an error and not an empty one
  const [billing, games, origin] = await Promise.all([getBilling(), getGames(), siteOrigin()]);

  const named = plans.find((item) => item.id === user.plan)?.name ?? user.plan;
  const plan = user.plan === "unlimited" ? "Unlimited" : user.custom ? `${named}, with ${jamNames(user.custom.jams)}` : named;

  return (
    <>
      <ProfileCard email={user.email} displayName={user.displayName} avatar={user.avatar} />
      <EmailCard email={user.email} hasPassword={user.hasPassword !== false} />
      <TelegramCard />

      <section className={styles.card} aria-label="Notifications">
        <h2>Notifications</h2>
        <p className={styles.note}>What your account tells you, by email or Telegram.</p>
        <Notifications solo={user.plan === "solo"} email={user.email} row />
      </section>
      <ConnectedApps docsAddress={`${origin}/mcp/docs`} />

      <section className={styles.card} aria-label="Plan">
        <h2>Plan</h2>

        <dl className={styles.facts}>
          <div>
            <dt>Plan</dt>
            <dd>
              {plan}
              {user.plan !== "unlimited" && <Link href="/dashboard/plans">Change</Link>}
            </dd>
          </div>
          <div>
            <dt>Games</dt>
            <dd>{user.gameLimit === null ? games.length : `${games.length} of ${user.gameLimit}`}</dd>
          </div>
        </dl>
      </section>

      {billing.enabled && user.plan !== "unlimited" && <SpendLimit initial={billing.overage} />}
    </>
  );
}

export default function AccountPage() {
  return (
    <div className={styles.page}>
      <h1>Account</h1>
      <p className={styles.lead}>Your profile, your email and what your games may spend.</p>

      <div className={styles.stack}>
        <Suspense fallback={null}>
          <Account />
        </Suspense>
      </div>
    </div>
  );
}
