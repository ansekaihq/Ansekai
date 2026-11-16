"use client";

import styles from "./check.module.css";

type CheckProps = {
  label: string;
  checked: boolean;
  hideLabel?: boolean; // Only screen readers hear it, for a box next to its own name
  onChange: (checked: boolean) => void;
};

// A box that fills with a little bounce, its tick draws itself in
export function Check({ label, checked, hideLabel = false, onChange }: CheckProps) {
  return (
    <button className={`${styles.check} nodrag`} type="button" role="checkbox" aria-checked={checked} aria-label={hideLabel ? label : undefined} onClick={() => onChange(!checked)}>
      <span className={styles.box} aria-hidden="true">
        <svg viewBox="0 0 16 16">
          <path d="M3.5 8.5l3 3 6-7" />
        </svg>
      </span>
      {!hideLabel && <span>{label}</span>}
    </button>
  );
}
