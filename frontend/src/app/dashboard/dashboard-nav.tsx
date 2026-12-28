"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

import type { Dictionary } from "@/lib/i18n";

import styles from "./dashboard.module.css";

// A server that lifted every limit has no plans to show
export function DashboardNav({ words, adminPath, plans = true }: { words: Dictionary["dashboard"]; adminPath?: string; plans?: boolean }) {
  const pathname = usePathname();
  const links = [
    { href: "/dashboard", label: words.games },
    ...(plans ? [{ href: "/dashboard/plans", label: words.plan }, { href: "/dashboard/balance", label: words.balance }, { href: "/dashboard/costs", label: words.costs }] : []),
    { href: "/dashboard/account", label: words.account },
    ...(adminPath ? [{ href: `/${adminPath}`, label: words.admin }] : []),
  ];

  return (
    <nav className={styles.nav} aria-label="Panel">
      {links.map((link) => (
        <Link key={link.href} href={link.href} aria-current={pathname === link.href || (link.href !== "/dashboard" && pathname.startsWith(`${link.href}/`)) ? "page" : undefined}>
          {link.label}
        </Link>
      ))}
    </nav>
  );
}
