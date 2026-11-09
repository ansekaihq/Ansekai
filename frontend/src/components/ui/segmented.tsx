"use client";

import styles from "./segmented.module.css";

type SegmentedProps<Value extends string> = {
  label: string;
  value: Value;
  options: { id: Value; label: string }[];
  onChange: (value: Value) => void;
};

// A row of pills instead of a native select, the chosen one slides under the pointer
export function Segmented<Value extends string>({ label, value, options, onChange }: SegmentedProps<Value>) {
  const index = Math.max(options.findIndex((option) => option.id === value), 0);

  return (
    <div className={styles.segmented} role="radiogroup" aria-label={label} style={{ "--count": options.length, "--index": index } as React.CSSProperties}>
      <i className={styles.thumb} aria-hidden="true" />
      {options.map((option) => (
        <button key={option.id} type="button" role="radio" aria-checked={option.id === value} onClick={() => onChange(option.id)}>
          {option.label}
        </button>
      ))}
    </div>
  );
}
