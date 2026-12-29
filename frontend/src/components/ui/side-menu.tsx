"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";
import type { ReactNode } from "react";

import { Arrow } from "./arrow";
import styles from "./side-menu.module.css";

// Line icons on a 24 grid, they take the color of the text
const icons: Record<string, ReactNode> = {
  home: <path d="M4 11l8-6.5 8 6.5M6.5 9.5V19h11V9.5" />,
  sdk: <path d="M9 7l-5 5 5 5M15 7l5 5-5 5" />,
  auth: <path d="M7 11V8a5 5 0 0110 0v3M5.5 11h13v9h-13zM12 15v2" />,
  data: <path d="M5 6c0-1.4 3.1-2.5 7-2.5s7 1.1 7 2.5v12c0 1.4-3.1 2.5-7 2.5s-7-1.1-7-2.5zM5 6c0 1.4 3.1 2.5 7 2.5s7-1.1 7-2.5M5 12c0 1.4 3.1 2.5 7 2.5s7-1.1 7-2.5" />,
  realtime: <path d="M3 12h4l2.5-6 5 12 2.5-6h4" />,
  storage: <path d="M3.5 7.5a2 2 0 012-2h4l2 2h7a2 2 0 012 2v8a2 2 0 01-2 2h-13a2 2 0 01-2-2z" />,
  cache: <path d="M13 3L5 13.5h6L10 21l8-10.5h-6z" />,
  mail: <path d="M4 6.5h16v11H4zM4.5 7l7.5 6 7.5-6" />,
  content: <path d="M4 5h8M8 5v2M5.5 7c.5 3 2.5 5 5 6M10.5 7c-.5 3-2.5 5-5.5 6.5M13 20l4-9 4 9M14.3 17h5.4" />,
  plugins: <path d="M9.5 4.5a2 2 0 014 0V6H17v3.5h1.5a2 2 0 010 4H17V18h-3.5v-1.5a2 2 0 00-4 0V18H6v-4.5h1.5a2 2 0 000-4H6V6h3.5z" />,
  loops: <path d="M19 12a7 7 0 01-12.3 4.6M5 12a7 7 0 0112.3-4.6M17.5 3.5v4h-4M6.5 20.5v-4h4" />,
  rooms: <path d="M3.5 10.5L12 4l8.5 6.5M5.5 9v10.5h13V9M10 19.5v-5h4v5" />,
  worlds: <path d="M3 19.5l5.5-9 4 6 2.5-3.5 6 6.5zM15.5 7.5a2 2 0 100-4 2 2 0 000 4z" />,
  setup: <path d="M4 7h10M18 7h2M4 17h4M12 17h8M14 4.5v5M8 14.5v5" />,
  site: <path d="M12 3.5a8.5 8.5 0 100 17 8.5 8.5 0 000-17zM3.5 12h17M12 3.5c2.3 2.3 3.5 5.2 3.5 8.5s-1.2 6.2-3.5 8.5c-2.3-2.3-3.5-5.2-3.5-8.5s1.2-6.2 3.5-8.5z" />,
  docs: <path d="M5 4.5h9.5L19 9v10.5H5zM14 4.5V9h5M8.5 12.5h7M8.5 16h5" />,
  landing: <path d="M4.5 5h15v14h-15zM4.5 9h15M8 13h8M8 16h5" />,
  network: <path d="M12 6.5a2.5 2.5 0 100-5 2.5 2.5 0 000 5zM5 22.5a2.5 2.5 0 100-5 2.5 2.5 0 000 5zM19 22.5a2.5 2.5 0 100-5 2.5 2.5 0 000 5zM12 6.5v5M12 11.5l-6 6M12 11.5l6 6" />,
  users: <path d="M9 11a3.5 3.5 0 100-7 3.5 3.5 0 000 7zM3 20c0-3.3 2.7-5.5 6-5.5s6 2.2 6 5.5M16 4.3a3.5 3.5 0 010 6.4M17.5 14.7c2.1.6 3.5 2.6 3.5 5.3" />,
  plans: <path d="M4 7.5l8-4 8 4-8 4zM4 12l8 4 8-4M4 16.5l8 4 8-4" />,
  lock: <path d="M7 11V8a5 5 0 0110 0v3M5.5 11h13v9h-13zM12 15v2" />,
  waitlist: <path d="M8.5 4.5h7M9 3h6v3H9zM6 5h-.5a1.5 1.5 0 00-1.5 1.5v13A1.5 1.5 0 005.5 21h13a1.5 1.5 0 001.5-1.5v-13A1.5 1.5 0 0018.5 5H18M8 11l1.5 1.5L12 10M8 16.5l1.5 1.5L12 15.5M14 11.5h3M14 17h3" />,
  requests: <path d="M3.5 6.5h17v11h-17zM3.5 10h17M7 14h4M15 14.5l1.2 1.2 2.3-2.4" />,
  jams: <path d="M7.5 8h9a4.5 4.5 0 014.4 5.4l-.6 3a2.4 2.4 0 01-4.3.9L14.5 15h-5L8 17.3a2.4 2.4 0 01-4.3-.9l-.6-3A4.5 4.5 0 017.5 8zM8.5 10.3v2.6M7.2 11.6h2.6M14.8 11.6h.01M16.8 11.6h.01M12 8V5.5" />,
  incidents: <path d="M3 13h3.5l2-5 3.5 10 2.5-7 1.5 2H21" />,
  stats: <path d="M4 20h16M7 16.5v-5M12 16.5V6.5M17 16.5v-8" />,
  operations: <path d="M4 5.5h16v5H4zM4 13.5h16v5H4zM7.5 8h.01M7.5 16h.01M11 8h5M11 16h5" />,
  observe: <path d="M2.5 12S6 5.5 12 5.5 21.5 12 21.5 12 18 18.5 12 18.5 2.5 12 2.5 12zM12 15a3 3 0 100-6 3 3 0 000 6z" />,
};

export type SideMenuItem = { href: string; icon: string; label: string; exact?: boolean };
export type SideMenuGroup = { label?: string; items: SideMenuItem[] };

// The menu on the left of a game and of the admin side, a page is open when the address starts with its link. The action is a button below the pages
export function SideMenu({ label, back, groups, action }: { label: string; back: { href: string; label: string }; groups: SideMenuGroup[]; action?: { icon: string; label: string; onClick: () => void } }) {
  const pathname = usePathname();

  return (
    <aside className={styles.menu}>
      <Link className={styles.back} href={back.href}>
        <Arrow />
        {back.label}
      </Link>

      <nav aria-label={label}>
        {groups.map((group, index) =>
          group.label ? (
            <div key={group.label} className={styles.menuGroup} role="group" aria-label={group.label}>
              <small>{group.label}</small>
              {group.items.map((item) => (
                <MenuLink key={item.href} item={item} pathname={pathname} />
              ))}
            </div>
          ) : (
            group.items.map((item) => <MenuLink key={`${index}-${item.href}`} item={item} pathname={pathname} />)
          ),
        )}
        {action && (
          <button type="button" onClick={action.onClick}>
            <svg viewBox="0 0 24 24" aria-hidden="true">
              {icons[action.icon]}
            </svg>
            {action.label}
          </button>
        )}
      </nav>
    </aside>
  );
}

function MenuLink({ item, pathname }: { item: SideMenuItem; pathname: string }) {
  const current = item.exact ? pathname === item.href : pathname === item.href || pathname.startsWith(`${item.href}/`);

  return (
    <Link href={item.href} aria-current={current ? "page" : undefined}>
      <svg viewBox="0 0 24 24" aria-hidden="true">
        {icons[item.icon]}
      </svg>
      {item.label}
    </Link>
  );
}
