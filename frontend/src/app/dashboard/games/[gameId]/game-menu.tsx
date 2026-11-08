"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";
import { useState, type ReactNode } from "react";

import { gameModules, moduleGroups } from "@/lib/modules";

import styles from "./game.module.css";

const icons: Record<(typeof moduleGroups)[number]["id"], ReactNode> = {
  auth: (
    <>
      <circle cx="12" cy="8" r="4" />
      <path d="M4 21a8 8 0 0 1 16 0" />
    </>
  ),
  storage: (
    <>
      <ellipse cx="12" cy="5.5" rx="8" ry="3" />
      <path d="M4 5.5v6c0 1.7 3.6 3 8 3s8-1.3 8-3v-6" />
      <path d="M4 11.5v6c0 1.7 3.6 3 8 3s8-1.3 8-3v-6" />
    </>
  ),
  server: (
    <>
      <path d="m8 7-5 5 5 5" />
      <path d="m16 7 5 5-5 5" />
    </>
  ),
};

export function GameMenu({ gameId }: { gameId: string }) {
  const pathname = usePathname();
  const root = `/dashboard/games/${gameId}`;
  const [closed, setClosed] = useState<string[]>([]);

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

        {moduleGroups.map((group) => {
          const modules = gameModules.filter((module) => module.group === group.id).map((module) => ({ ...module, href: `${root}${module.path}` }));
          const here = modules.some((module) => pathname.startsWith(module.href));

          // The group of the open page never folds, the page would vanish from the menu
          const open = here || !closed.includes(group.id);

          return (
            <div key={group.id} className={styles.menuGroup}>
              <button
                className={styles.menuGroupHead}
                type="button"
                aria-expanded={open}
                disabled={here}
                onClick={() => setClosed(open ? [...closed, group.id] : closed.filter((id) => id !== group.id))}
              >
                <svg viewBox="0 0 24 24" width="17" height="17" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                  {icons[group.id]}
                </svg>
                {group.label}
                <i aria-hidden="true" />
              </button>

              <div className={styles.menuGroupItems} hidden={!open}>
                {modules.map((module) => (
                  <Link key={module.href} href={module.href} aria-current={pathname.startsWith(module.href) ? "page" : undefined}>
                    {module.label}
                  </Link>
                ))}
              </div>
            </div>
          );
        })}
      </nav>
    </aside>
  );
}
