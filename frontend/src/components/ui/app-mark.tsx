import { knownApp } from "@/lib/known-apps";

import styles from "./app-mark.module.css";

// The mark of a program connected over OAuth: its own logo when it sent one, the icon of a known AI app, or its first letter
export function AppMark({ name, logo, size = "large" }: { name: string; logo: string; size?: "large" | "small" }) {
  const known = knownApp(name);
  const tile = `${styles.tile} ${size === "small" ? styles.small : ""}`;

  if (logo) {
    return (
      <span className={tile}>
        {/* eslint-disable-next-line @next/next/no-img-element -- the address is the program's own, the optimizer would fetch any site */}
        <img src={logo} alt={`Logo of ${name}`} referrerPolicy="no-referrer" />
      </span>
    );
  }

  if (known) {
    // The shapes are constants of this file's list, nothing a program sent
    return (
      <span className={tile} style={{ background: known.color }} title={known.name}>
        <svg viewBox="0 0 24 24" fill="currentColor" fillRule="evenodd" aria-hidden="true" dangerouslySetInnerHTML={{ __html: known.svg }} />
      </span>
    );
  }

  return <span className={`${tile} ${styles.letter}`}>{name.trim().slice(0, 1).toUpperCase() || "?"}</span>;
}
