import Link from "next/link";
import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { ReturnAfterSignIn } from "@/components/motion/return-after-sign-in";
import { getCurrentUser } from "@/lib/auth";
import { dictionaries } from "@/lib/i18n";
import { initials } from "@/lib/initials";
import { getSite } from "@/lib/site";

import styles from "./dashboard.module.css";
import { DashboardNav } from "./dashboard-nav";
import { SignOutButton } from "./sign-out-button";

// The words follow the language of the site, the admin also sees the way to its side
async function Chrome() {
  const [site, user] = await Promise.all([getSite(), getCurrentUser()]);
  const words = dictionaries[site.language].dashboard;

  return (
    <>
      <DashboardNav words={words} adminPath={user?.adminPath} plans={user?.plan !== "unlimited"} />
      {user && (
        <Link className={styles.me} href="/dashboard/account" aria-label={words.account} title={user.displayName || user.email}>
          {/* eslint-disable-next-line @next/next/no-img-element -- A picture of the account behind its cookie, nothing to optimize */}
          {user.avatar ? <img src={user.avatar} alt={user.displayName || user.email} width={36} height={36} /> : initials(user.displayName, user.email)}
        </Link>
      )}
      <SignOutButton label={words.signOut} />
    </>
  );
}

// A suspended account sees why nothing changes, a banned one never gets this far
async function HeldNotice() {
  const [site, user] = await Promise.all([getSite(), getCurrentUser()]);

  if (!user?.hold) {
    return null;
  }

  const words = dictionaries[site.language].dashboard;
  const until = user.hold.until ? words.until.replace("{date}", new Date(user.hold.until).toLocaleDateString(site.language)) : words.forGood;

  return (
    <p className={styles.held} role="status">
      {words.suspended.replace("{until}", until)}
    </p>
  );
}

// Games stopped for the game limit of the plan, also after a game jam, or a payment that failed: the way out is one click away
async function PlanNotice() {
  const [site, user] = await Promise.all([getSite(), getCurrentUser()]);

  if (!user || user.hold || (!user.lockedGames && !user.paymentFailed)) {
    return null;
  }

  const words = dictionaries[site.language].dashboard;

  return (
    <p className={styles.held} role="alert">
      {(user.lockedGames ? (user.lockedByPayment ? words.gamesLockedPayment : words.gamesLocked) : words.paymentFailed).replace("{count}", String(user.lockedGames))}{" "}
      {user.plan !== "unlimited" && <Link href="/dashboard/plans">{user.lockedByPayment || user.paymentFailed ? words.payAgain : words.seePlans}</Link>}
    </p>
  );
}

export default function DashboardLayout({ children }: LayoutProps<"/dashboard">) {
  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/dashboard" />
        <Suspense fallback={<nav className={styles.nav} />}>
          <Chrome />
        </Suspense>
      </header>

      <main className={styles.main}>
        <Suspense fallback={null}>
          <HeldNotice />
          <PlanNotice />
        </Suspense>
        {children}
      </main>
      <ReturnAfterSignIn />
    </div>
  );
}
