"use client";

import styles from "./switch.module.css";

type SwitchProps = {
  label: string;
  text?: string;
  checked: boolean;
  onChange: (checked: boolean) => void;
};

// Only the switch, for a list whose rows say what it is about. The label is for who can't see the row
export function Switch({ label, checked, disabled, onChange }: { label: string; checked: boolean; disabled?: boolean; onChange: (checked: boolean) => void }) {
  return (
    <button className={styles.bare} type="button" role="switch" aria-checked={checked} aria-label={label} disabled={disabled} onClick={() => onChange(!checked)}>
      <span className={styles.track} aria-hidden="true">
        <i />
      </span>
    </button>
  );
}

// A whole row that flips, the click works anywhere on it
export function SwitchRow({ label, text, checked, onChange }: SwitchProps) {
  return (
    <button className={styles.row} type="button" role="switch" aria-checked={checked} onClick={() => onChange(!checked)}>
      <span className={styles.words}>
        <b>{label}</b>
        {text && <small>{text}</small>}
      </span>
      <span className={styles.track} aria-hidden="true">
        <i />
      </span>
    </button>
  );
}
