"use client";

import { useEffect, useRef, useState, type KeyboardEvent, type ReactNode } from "react";

import styles from "./costs.module.css";
import { CostsIcon } from "./costs-icon";

export type Choice = { id: string; name: string; badge?: { text: string; tone: string }; aside?: string };

type PickerProps = {
  label: string; // Read by screen readers, the button shows the choice
  value: string;
  choices: Choice[];
  find?: string; // The words in its search, without them it has none
  children: ReactNode; // What the button shows
  onPick: (id: string) => void;
};

// A button with a list under it. Fifteen games are too many for tabs, so the list can be searched: Enter takes the first one
export function CostsPicker({ label, value, choices, find, children, onPick }: PickerProps) {
  const [open, setOpen] = useState(false);
  const [query, setQuery] = useState("");
  const whole = useRef<HTMLDivElement>(null);
  const button = useRef<HTMLButtonElement>(null);
  const wanted = query.trim().toLowerCase();
  const found = choices.filter((choice) => choice.name.toLowerCase().includes(wanted));

  useEffect(() => {
    if (!open) {
      return;
    }

    const outside = (event: PointerEvent) => {
      if (!whole.current?.contains(event.target as Node)) {
        setOpen(false);
      }
    };

    whole.current?.querySelector<HTMLElement>("input, [aria-selected=true]")?.focus();
    document.addEventListener("pointerdown", outside, true);

    return () => document.removeEventListener("pointerdown", outside, true);
  }, [open]);

  function pick(id: string) {
    setOpen(false);
    button.current?.focus({ preventScroll: true });
    onPick(id);
  }

  function keys(event: KeyboardEvent<HTMLDivElement>) {
    if (!open) {
      return;
    }

    if (event.key === "Escape") {
      event.stopPropagation();
      setOpen(false);
      button.current?.focus({ preventScroll: true });
    } else if (event.key === "Enter" && event.target instanceof HTMLInputElement) {
      event.preventDefault();

      if (found[0]) {
        pick(found[0].id);
      }
    } else if (event.key === "ArrowDown" || event.key === "ArrowUp") {
      const stops = [...event.currentTarget.querySelectorAll<HTMLElement>("input, [role=option]")];
      const next = stops.indexOf(document.activeElement as HTMLElement) + (event.key === "ArrowDown" ? 1 : -1);

      event.preventDefault();
      stops[Math.min(Math.max(next, 0), stops.length - 1)]?.focus();
    }
  }

  return (
    <div ref={whole} className={styles.picker} onKeyDown={keys}>
      <button
        ref={button}
        className={styles.pick}
        type="button"
        aria-label={`${label}: ${choices.find((choice) => choice.id === value)?.name ?? ""}`}
        aria-haspopup="listbox"
        aria-expanded={open}
        onClick={() => {
          setQuery("");
          setOpen(!open);
        }}
      >
        {children}
        <CostsIcon name="down" size={16} />
      </button>

      {open && (
        <div className={styles.menu} data-narrow={!find}>
          {find && (
            <label>
              <CostsIcon name="search" size={18} />
              <input value={query} placeholder={find} aria-label={find} autoComplete="off" onChange={(event) => setQuery(event.target.value)} />
            </label>
          )}

          <ul role="listbox" aria-label={label} data-lenis-prevent>
            {found.map((choice) => (
              <li key={choice.id} role="presentation">
                <button type="button" role="option" aria-selected={choice.id === value} onClick={() => pick(choice.id)}>
                  {choice.badge && (
                    <span className={styles.badge} data-tiny style={{ background: choice.badge.tone }}>
                      {choice.badge.text}
                    </span>
                  )}
                  <span className={styles.name}>{choice.name}</span>
                  {choice.aside && <span className={styles.aside}>{choice.aside}</span>}
                </button>
              </li>
            ))}
            {found.length === 0 && <li className={styles.none}>No game has this name.</li>}
          </ul>
        </div>
      )}
    </div>
  );
}
