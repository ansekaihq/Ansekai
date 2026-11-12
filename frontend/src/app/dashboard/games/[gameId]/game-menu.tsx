"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

import { Arrow } from "@/components/ui/arrow";
import { gameModules, moduleGroups } from "@/lib/modules";

import styles from "./game.module.css";

// Line icons on a 24 grid, they take the color of the text
const icons: Record<string, React.ReactNode> = {
  home: <path d="M4 11l8-6.5 8 6.5M6.5 9.5V19h11V9.5" />,
  sdk: <path d="M9 7l-5 5 5 5M15 7l5 5-5 5" />,
  auth: <path d="M7 11V8a5 5 0 0110 0v3M5.5 11h13v9h-13zM12 15v2" />,
  data: <path d="M5 6c0-1.4 3.1-2.5 7-2.5s7 1.1 7 2.5v12c0 1.4-3.1 2.5-7 2.5s-7-1.1-7-2.5zM5 6c0 1.4 3.1 2.5 7 2.5s7-1.1 7-2.5M5 12c0 1.4 3.1 2.5 7 2.5s7-1.1 7-2.5" />,
  realtime: <path d="M3 12h4l2.5-6 5 12 2.5-6h4" />,
  storage: <path d="M3.5 7.5a2 2 0 012-2h4l2 2h7a2 2 0 012 2v8a2 2 0 01-2 2h-13a2 2 0 01-2-2z" />,
  cache: <path d="M13 3L5 13.5h6L10 21l8-10.5h-6z" />,
  plugins: <path d="M9.5 4.5a2 2 0 014 0V6H17v3.5h1.5a2 2 0 010 4H17V18h-3.5v-1.5a2 2 0 00-4 0V18H6v-4.5h1.5a2 2 0 000-4H6V6h3.5z" />,
  loops: <path d="M19 12a7 7 0 01-12.3 4.6M5 12a7 7 0 0112.3-4.6M17.5 3.5v4h-4M6.5 20.5v-4h4" />,
};

function MenuLink({ href, icon, label, current }: { href: string; icon: string; label: string; current: boolean }) {
  return (
    <Link href={href} aria-current={current ? "page" : undefined}>
      <svg viewBox="0 0 24 24" aria-hidden="true">
        {icons[icon]}
      </svg>
      {label}
    </Link>
  );
}

export function GameMenu({ gameId }: { gameId: string }) {
  const pathname = usePathname();
  const root = `/dashboard/games/${gameId}`;

  return (
    <aside className={styles.menu}>
      <Link className={styles.back} href="/dashboard">
        <Arrow />
        All games
      </Link>

      <nav aria-label="Game">
        <MenuLink href={root} icon="home" label="Home" current={pathname === root} />
        <MenuLink href={`${root}/sdk`} icon="sdk" label="SDK" current={pathname === `${root}/sdk`} />

        {moduleGroups.map((group) => (
          <div key={group.id} className={styles.menuGroup} role="group" aria-label={group.label}>
            <small>{group.label}</small>

            {gameModules
              .filter((module) => module.group === group.id)
              .map((module) => {
                const href = `${root}${module.path}`;

                return <MenuLink key={href} href={href} icon={module.id} label={module.label} current={pathname.startsWith(href)} />;
              })}
          </div>
        ))}
      </nav>
    </aside>
  );
}
