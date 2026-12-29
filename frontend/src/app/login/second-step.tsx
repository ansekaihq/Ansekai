"use client";

import { useEffect, useState } from "react";

import styles from "./login.module.css";

// Six boxes over one input: typing, a paste and the code the phone suggests all land in the input, the boxes only draw it.
// The sixth digit sends the code on its own. Under another field that comes first they don't take the focus
export function CodeBoxes({ value, label, disabled, focus = true, onChange, onFull }: { value: string; label: string; disabled: boolean; focus?: boolean; onChange: (code: string) => void; onFull: (code: string) => void }) {
  const [focused, setFocused] = useState(false);
  const digits = value.replace(/\D/g, "").slice(0, 6);

  return (
    <div className={styles.boxes}>
      {Array.from({ length: 6 }, (_, index) => (
        <span key={index} className={`${styles.box} ${index < digits.length ? styles.boxFilled : ""} ${focused && index === digits.length ? styles.boxCurrent : ""}`} aria-hidden="true">
          {digits[index] ?? ""}
        </span>
      ))}
      <input
        className={styles.boxInput}
        type="text"
        name="code"
        inputMode="numeric"
        autoComplete="one-time-code"
        aria-label={label}
        maxLength={6}
        required
        autoFocus={focus}
        disabled={disabled}
        value={digits}
        onFocus={() => setFocused(true)}
        onBlur={() => setFocused(false)}
        onChange={(event) => {
          const next = event.target.value.replace(/\D/g, "").slice(0, 6);

          onChange(next);

          if (next.length === 6) {
            onFull(next);
          }
        }}
      />
    </div>
  );
}

// The seconds the code of the app has left: codes change every 30 seconds by the clock, so this one counts the same way
export function CodeWindow({ label }: { label: string }) {
  const [left, setLeft] = useState<number | null>(null);

  useEffect(() => {
    const tick = () => setLeft(30 - (Math.floor(Date.now() / 1000) % 30));

    tick();
    const timer = window.setInterval(tick, 250);

    return () => window.clearInterval(timer);
  }, []);

  // The ring is 94.25 long, 2 * pi * 15
  return (
    <span className={styles.window} role="timer" aria-label={label}>
      <svg viewBox="0 0 36 36" aria-hidden="true">
        <circle cx="18" cy="18" r="15" fill="none" stroke="#fff" strokeWidth="3.5" />
        <circle cx="18" cy="18" r="15" fill="none" stroke="var(--brand)" strokeWidth="3.5" strokeLinecap="round" strokeDasharray="94.25" strokeDashoffset={left === null ? 0 : 94.25 * (1 - left / 30)} />
      </svg>
      {left}
    </span>
  );
}
