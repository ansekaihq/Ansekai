"use client";

import styles from "./switch.module.css";

type SwitchProps = {
  label: string;
  text?: string;
  checked: boolean;
  onChange: (checked: boolean) => void;
};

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
