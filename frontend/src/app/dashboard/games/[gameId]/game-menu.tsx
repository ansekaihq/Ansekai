"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

import { gameModules } from "@/lib/modules";

import styles from "./game.module.css";

export function GameMenu({ gameId }: { gameId: string }) {
  const pathname = usePathname();
  const root = `/dashboard/games/${gameId}`;
  const modules = gameModules.map((module) => ({ href: `${root}${module.path}`, label: module.label }));

  return (
    <aside className={styles.menu}>
      <Link className={styles.back} href="/dashboard">
        ← All games
      </Link>

      <nav aria-label="Game">
        <Link href={root} aria-current={pathname === root ? "page" : undefined}>
          Home
        </Link>

        <Link href={`${root}/sdk`} aria-current={pathname === `${root}/sdk` ? "page" : undefined}>
          SDK
        </Link>

        <small>Modules</small>

        {modules.map((module) => (
          <Link key={module.href} href={module.href} aria-current={pathname.startsWith(module.href) ? "page" : undefined}>
            {module.label}
          </Link>
        ))}
      </nav>
    </aside>
  );
}
