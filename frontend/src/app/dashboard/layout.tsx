import { Logo } from "@/components/logo";

import styles from "./dashboard.module.css";
import { DashboardNav } from "./dashboard-nav";
import { SignOutButton } from "./sign-out-button";

export default function DashboardLayout({ children }: LayoutProps<"/dashboard">) {
  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/dashboard" />
        <DashboardNav />
        <SignOutButton />
      </header>

      <main className={styles.main}>{children}</main>
    </div>
  );
}
