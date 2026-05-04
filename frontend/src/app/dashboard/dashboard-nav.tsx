"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

import styles from "./dashboard.module.css";

const links = [
  { href: "/dashboard", label: "Games" },
  { href: "/dashboard/plans", label: "Plan" },
];

export function DashboardNav() {
  const pathname = usePathname();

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
