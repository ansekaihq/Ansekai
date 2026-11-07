import Link from "next/link";

import styles from "./logo.module.css";

type LogoProps = {
  href: string;
};

export function Logo({ href }: LogoProps) {
  return (
    <Link className={styles.logo} href={href}>
      <span className={styles.mark} aria-hidden="true" />
      ANTEIKU
    </Link>
  );
}
