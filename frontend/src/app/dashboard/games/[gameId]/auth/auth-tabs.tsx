"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

import styles from "../game.module.css";

export function AuthTabs({ gameId }: { gameId: string }) {
  const pathname = usePathname();
  const root = `/dashboard/games/${gameId}/auth`;

  const tabs = [
    { href: root, label: "Methods" },
    { href: `${root}/users`, label: "Users" },
  ];

  return (
    <nav className={styles.subnav} aria-label="Auth">
      {tabs.map((tab) => (
        <Link key={tab.href} href={tab.href} data-iris="off" aria-current={pathname === tab.href ? "page" : undefined}>
          {tab.label}
        </Link>
      ))}
    </nav>
  );
}
