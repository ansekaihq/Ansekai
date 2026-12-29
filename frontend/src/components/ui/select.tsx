"use client";

import { useEffect, useId, useLayoutEffect, useRef, useState, type KeyboardEvent } from "react";
import { createPortal } from "react-dom";

import styles from "./select.module.css";

export type SelectOption = { value: string; label: string; color?: string; font?: string };

type SelectProps = {
  label: string; // Read by screen readers, the button shows the choice
  value: string;
  options: SelectOption[];
  placeholder?: string;
  small?: boolean;
  className?: string;
  onChange: (value: string) => void;
};

type Place = { left: number; top: number; width: number; up: boolean; host: Element }; // Behind an open dialog nothing can be reached, there the list stands inside of it

const listHeight = 260; // Above this much room under the button, the list opens upwards

// A select of the site instead of the one of the browser: the list opens over everything, so a node on a zoomed canvas can show it whole
export function Select({ label, value, options, placeholder = "Choose…", small = false, className = "", onChange }: SelectProps) {
  const [open, setOpen] = useState(false);
  const [active, setActive] = useState(0);
  const [place, setPlace] = useState<Place | null>(null);
  const trigger = useRef<HTMLButtonElement>(null);
  const list = useRef<HTMLUListElement>(null);
  const id = useId();
  const index = options.findIndex((option) => option.value === value);
  const chosen = options[index];

  useLayoutEffect(() => {
    if (!open || !trigger.current) {
      return;
    }

    const box = trigger.current.getBoundingClientRect();
    const below = window.innerHeight - box.bottom;
    const up = below < listHeight && box.top > below;

    setPlace({ left: box.left, top: up ? box.top - 6 : box.bottom + 6, width: Math.max(box.width, 140), up, host: trigger.current.closest("dialog") ?? document.body });
  }, [open]);

  // A click, a wheel or a resize anywhere else closes it, the list never floats away from its button
  useEffect(() => {
    if (!open) {
      return;
    }

    const outside = (event: Event) => {
      const target = event.target as Node;

      if (!trigger.current?.contains(target) && !list.current?.contains(target)) {
        setOpen(false);
      }
    };
    const close = () => setOpen(false);

    document.addEventListener("pointerdown", outside, true);
    document.addEventListener("wheel", outside, true);
    window.addEventListener("resize", close);

    return () => {
      document.removeEventListener("pointerdown", outside, true);
      document.removeEventListener("wheel", outside, true);
      window.removeEventListener("resize", close);
    };
  }, [open]);

  useEffect(() => {
    list.current?.children[active]?.scrollIntoView({ block: "nearest" });
  }, [active, open]);

  function show() {
    setActive(Math.max(index, 0));
    setOpen(true);
  }

  function choose(next: number) {
    const option = options[next];

    setOpen(false);
    trigger.current?.focus();

    if (option && option.value !== value) {
      onChange(option.value);
    }
  }

  function keys(event: KeyboardEvent) {
    const last = options.length - 1;
    const moves: Record<string, () => number> = {
      ArrowDown: () => Math.min(active + 1, last),
      ArrowUp: () => Math.max(active - 1, 0),
      Home: () => 0,
      End: () => last,
    };

    if (moves[event.key]) {
      event.preventDefault();

      if (open) {
        setActive(moves[event.key]!());
      } else {
        show();
      }
    } else if (event.key === "Enter" || event.key === " ") {
      event.preventDefault();

      if (open) {
        choose(active);
      } else {
        show();
      }
    } else if (event.key === "Escape" && open) {
      event.preventDefault();
      event.stopPropagation();
      setOpen(false);
    } else if (event.key === "Tab") {
      setOpen(false);
    }
  }

  return (
    <>
      <button
        ref={trigger}
        className={`${styles.trigger} ${small ? styles.small : ""} ${className} nodrag nowheel`}
        type="button"
        role="combobox"
        aria-label={label}
        aria-expanded={open}
        aria-controls={id}
        aria-activedescendant={open ? `${id}-${active}` : undefined}
        onClick={() => (open ? setOpen(false) : show())}
        onKeyDown={keys}
      >
        {chosen?.color && <i className={styles.swatch} style={{ background: chosen.color }} aria-hidden="true" />}
        <span className={chosen ? "" : styles.placeholder} style={{ fontFamily: chosen?.font }}>
          {chosen?.label ?? placeholder}
        </span>
        <svg className={styles.chevron} viewBox="0 0 16 16" aria-hidden="true">
          <path d="M4 6l4 4 4-4" />
        </svg>
      </button>

      {open &&
        place &&
        createPortal(
          <ul
            ref={list}
            id={id}
            className={`${styles.list} ${place.up ? styles.up : ""}`}
            role="listbox"
            aria-label={label}
            style={{ left: place.left, top: place.top, minWidth: place.width }}
            data-lenis-prevent
          >
            {options.length === 0 && <li className={styles.none}>Nothing to choose yet</li>}

            {options.map((option, item) => (
              <li
                key={option.value}
                id={`${id}-${item}`}
                role="option"
                aria-selected={option.value === value}
                className={item === active ? styles.active : ""}
                onPointerEnter={() => setActive(item)}
                onClick={() => choose(item)}
              >
                {option.color && <i className={styles.swatch} style={{ background: option.color }} aria-hidden="true" />}
                <span style={{ fontFamily: option.font }}>{option.label}</span>
                <svg className={styles.tick} viewBox="0 0 16 16" aria-hidden="true">
                  <path d="M3.5 8.5l3 3 6-7" />
                </svg>
              </li>
            ))}
          </ul>,
          place.host,
        )}
    </>
  );
}
