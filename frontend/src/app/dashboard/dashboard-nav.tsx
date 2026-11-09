"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

import type { Dictionary } from "@/lib/i18n";

import styles from "./dashboard.module.css";

export function DashboardNav({ words, adminPath }: { words: Dictionary["dashboard"]; adminPath?: string }) {
  const pathname = usePathname();
  const links = [
    { href: "/dashboard", label: words.games },
    { href: "/dashboard/plans", label: words.plan },
    ...(adminPath ? [{ href: `/${adminPath}`, label: words.admin }] : []),
  ];

  return (
    <nav className={styles.nav} aria-label="Panel">
      {links.map((link) => (
        <Link key={link.href} href={link.href} aria-current={pathname === link.href ? "page" : undefined}>
          {link.label}
        </Link>
      ))}
    </nav>
  );
}
