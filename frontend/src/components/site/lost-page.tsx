import Link from "next/link";

import { Logo } from "@/components/logo";
import { Arrow } from "@/components/ui/arrow";

import styles from "./lost-page.module.css";

type Icon = "home" | "panel" | "docs" | "retry" | "mail";

// A way out: a link, or a button like trying again
export type Way = { title: string; text: string; icon: Icon; tone: "brand" | "green" | "pink"; href?: string; onClick?: () => void };

const paths: Record<Icon, React.ReactNode> = {
  home: <path d="M3 11 12 4l9 7v8a2 2 0 0 1-2 2h-4v-6H9v6H5a2 2 0 0 1-2-2z" />,
  panel: (
    <>
      <rect x="3" y="4" width="18" height="16" rx="3" />
      <path d="M3 9h18M8 4v5" />
    </>
  ),
  docs: <path d="M4 5a2 2 0 0 1 2-2h12v16H6a2 2 0 0 0-2 2zM4 21V5M9 8h5" />,
  retry: <path d="M21 12a9 9 0 1 1-3-6.7L21 8M21 3v5h-5" />,
  mail: (
    <>
      <rect x="3" y="5" width="18" height="14" rx="3" />
      <path d="m4 7 8 6 8-6" />
    </>
  ),
};

function Card({ way, go }: { way: Way; go: string }) {
  const inside = (
    <>
      <span className={styles.top}>
        <i className={styles.icon} data-tone={way.tone}>
          <svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
            {paths[way.icon]}
          </svg>
        </i>
        <span>
          <b>{way.title}</b>
          <small>{way.text}</small>
        </span>
      </span>
      <span className={styles.go} aria-label={go}>
        <Arrow to="right" />
      </span>
    </>
  );

  if (way.onClick) {
    return (
      <button type="button" className={styles.card} onClick={way.onClick}>
        {inside}
      </button>
    );
  }

  return way.href?.startsWith("/") ? (
    <Link className={styles.card} href={way.href}>
      {inside}
    </Link>
  ) : (
    <a className={styles.card} href={way.href}>
      {inside}
    </a>
  );
}

// A page that stands where something went wrong: what happened in a sentence and the ways on from here, the code only in the corner
export function LostPage({ code, title, text, ways, go, warm = false }: { code: string; title: string; text: string; ways: Way[]; go: string; warm?: boolean }) {
  return (
    <div className={styles.page} data-warm={warm}>
      <header className={styles.header}>
        <Logo href="/" />
        <span className={styles.code}>{code}</span>
      </header>

      <main className={styles.main}>
        <h1 className={styles.title}>{title}</h1>
        <p className={styles.text}>{text}</p>

        <nav className={styles.ways} aria-label={title}>
          {ways.map((way) => (
            <Card key={way.title} way={way} go={go} />
          ))}
        </nav>
      </main>
    </div>
  );
}
