import Link from "next/link";

import styles from "./logo.module.css";

type LogoProps = {
  href: string;
};

export function Logo({ href }: LogoProps) {
  return (
    <Link className={styles.logo} href={href}>
      <span className={`${styles.mark} glass`} aria-hidden="true">
        <svg viewBox="0 0 24 24" width="18" height="18" fill="none">
          <path d="M12 3 21 20H15.5L12 13 8.5 20H3L12 3Z" fill="currentColor" />
        </svg>
      </span>
      Anteiku
    </Link>
  );
}
