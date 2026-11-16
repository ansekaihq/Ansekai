import Image from "next/image";
import Link from "next/link";

import styles from "./logo.module.css";

type LogoProps = {
  href: string;
};

export function Logo({ href }: LogoProps) {
  return (
    <Link className={styles.logo} href={href} aria-label="Ansekai">
      <Image className={styles.mark} src="/logo.svg" width={36} height={36} alt="" unoptimized />
    </Link>
  );
}
