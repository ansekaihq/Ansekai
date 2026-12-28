import type { ReactNode } from "react";

import styles from "./empty.module.css";

type EmptyProps = {
  icon: ReactNode; // The paths of an icon of 24 by 24
  title: string;
  children: ReactNode; // What will be here, and how it gets here
  action?: ReactNode; // A button or a link, it gets its look here
  card?: boolean; // It is the whole card and doesn't stand in one
};

// A place that has nothing in it yet: it says what comes there and offers the next step
export function Empty({ icon, title, children, action, card = false }: EmptyProps) {
  return (
    <div className={styles.empty} data-card={card}>
      <span className={styles.icon}>
        <svg viewBox="0 0 24 24" aria-hidden="true">
          {icon}
        </svg>
      </span>
      <h3>{title}</h3>
      <p>{children}</p>
      {action}
    </div>
  );
}
