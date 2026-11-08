"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

import { gameModules, moduleGroups } from "@/lib/modules";

import styles from "./game.module.css";

export function GameMenu({ gameId }: { gameId: string }) {
  const pathname = usePathname();
  const root = `/dashboard/games/${gameId}`;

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

        {moduleGroups.map((group) => (
          <div key={group.id} className={styles.menuGroup} role="group" aria-label={group.label}>
            <small>{group.label}</small>

            {gameModules
              .filter((module) => module.group === group.id)
              .map((module) => {
                const href = `${root}${module.path}`;

                return (
                  <Link key={href} href={href} aria-current={pathname.startsWith(href) ? "page" : undefined}>
                    {module.label}
                  </Link>
                );
              })}
          </div>
        ))}
      </nav>
    </aside>
  );
}
