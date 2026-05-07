import Image from "next/image";
import Link from "next/link";

import styles from "./logo.module.css";

type LogoProps = {
  href: string;
};

export function Logo({ href }: LogoProps) {
  return (
    <Link className={styles.logo} href={href}>
      <Image className={styles.mark} src="/logo.svg" width={28} height={28} alt="" unoptimized />
      ANTEIKU
    </Link>
  );
}
