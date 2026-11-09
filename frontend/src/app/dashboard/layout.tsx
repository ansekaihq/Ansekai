import { Suspense } from "react";

import { Logo } from "@/components/logo";
import { getCurrentUser } from "@/lib/auth";
import { dictionaries } from "@/lib/i18n";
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
      <DashboardNav words={words} adminPath={user?.adminPath} />
      <SignOutButton label={words.signOut} />
    </>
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

      <main className={styles.main}>{children}</main>
    </div>
  );
}
