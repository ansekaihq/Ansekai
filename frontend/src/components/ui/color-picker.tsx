"use client";

import { useEffect, useId, useLayoutEffect, useRef, useState, type KeyboardEvent, type PointerEvent } from "react";
import { createPortal } from "react-dom";

import { fromHsv, isHex, toHsv, type Hsv } from "@/lib/color";

import styles from "./color-picker.module.css";

type ColorPickerProps = {
  label: string;
  value: string; // Like #5b4bff
  swatches?: string[]; // Colors that are used already
  warning?: string; // Said below the colors, like that a text is hard to read
  onChange: (color: string) => void;
};

type EyeDropperWindow = Window & { EyeDropper?: new () => { open: () => Promise<{ sRGBHex: string }> } };

const width = 268;
const height = 340; // About, for the side it opens to

// The color of the site instead of the one of the browser, which looks different on every machine: a field, the hue, the code and the colors that are there already
export function ColorPicker({ label, value, swatches = [], warning, onChange }: ColorPickerProps) {
  const [open, setOpen] = useState(false);
  const [place, setPlace] = useState({ left: 0, top: 0 });
  const [hsv, setHsv] = useState<Hsv>(() => toHsv(value));
  const [typed, setTyped] = useState<string | null>(null);
  const trigger = useRef<HTMLButtonElement>(null);
  const panel = useRef<HTMLDivElement>(null);
  const id = useId();

  // Grey has no hue and black no strength: what the hand picked stays as long as it gives the same color
  const shown = fromHsv(hsv) === value ? hsv : toHsv(value);

  useLayoutEffect(() => {
    if (!open || !trigger.current) {
      return;
    }

    // Beside the panel the button stands in, so nothing of it is covered
    const box = trigger.current.getBoundingClientRect();
    const around = (trigger.current.closest("[data-panel]") ?? trigger.current).getBoundingClientRect();
    const left = around.left > width + 16 ? around.left - width - 10 : Math.min(around.right + 10, window.innerWidth - width - 8);
    const fits = left >= 8 && left + width <= window.innerWidth;

    setPlace({ left: fits ? left : Math.max(8, (window.innerWidth - width) / 2), top: Math.max(8, Math.min(fits ? box.top - 60 : box.bottom + 8, window.innerHeight - height - 8)) });
  }, [open]);

  useEffect(() => {
    if (!open) {
      return;
    }

    const outside = (event: Event) => {
      const target = event.target as Node;

      if (!trigger.current?.contains(target) && !panel.current?.contains(target)) {
        setOpen(false);
      }
    };

    document.addEventListener("pointerdown", outside, true);

    return () => document.removeEventListener("pointerdown", outside, true);
  }, [open]);

  function pick(next: Hsv) {
    setHsv(next);
    setTyped(null);
    onChange(fromHsv(next));
  }

  // The hand may leave the field while it drags, the color stays at the edge then
  function drag(event: PointerEvent<HTMLDivElement>, take: (x: number, y: number) => Hsv) {
    if (event.type === "pointerdown") {
      event.currentTarget.setPointerCapture(event.pointerId);
    } else if (!event.currentTarget.hasPointerCapture(event.pointerId)) {
      return;
    }

    const box = event.currentTarget.getBoundingClientRect();
    const part = (at: number, start: number, size: number) => Math.max(0, Math.min(1, (at - start) / size));

    pick(take(part(event.clientX, box.left, box.width), part(event.clientY, box.top, box.height)));
  }

  function step(event: KeyboardEvent, moves: Record<string, Partial<Hsv>>) {
    const move = moves[event.key];

    if (move) {
      event.preventDefault();
      pick({ ...shown, ...move });
    }
  }

  const clamp = (number: number) => Math.max(0, Math.min(1, number));

  return (
    <>
      <button
        ref={trigger}
        className={styles.trigger}
        type="button"
        aria-label={`${label}, ${value}`}
        aria-expanded={open}
        aria-controls={open ? id : undefined}
        onClick={() => {
          setTyped(null);
          setOpen(!open);
        }}
      >
        <i style={{ background: value }} />
        <span>{value}</span>
      </button>

      {open &&
        createPortal(
          <div
            ref={panel}
            id={id}
            className={styles.panel}
            role="dialog"
            aria-label={label}
            style={{ left: place.left, top: place.top, width }}
            onKeyDown={(event) => {
              if (event.key === "Escape") {
                event.stopPropagation();
                setOpen(false);
                trigger.current?.focus();
              }
            }}
          >
            <div
              className={styles.field}
              role="slider"
              tabIndex={0}
              aria-label="Strength and light"
              aria-valuenow={Math.round(shown.s * 100)}
              aria-valuetext={`${Math.round(shown.s * 100)} percent strong, ${Math.round(shown.v * 100)} percent light`}
              style={{ backgroundColor: `hsl(${shown.h} 100% 50%)` }}
              onPointerDown={(event) => drag(event, (x, y) => ({ h: shown.h, s: x, v: 1 - y }))}
              onPointerMove={(event) => drag(event, (x, y) => ({ h: shown.h, s: x, v: 1 - y }))}
              onKeyDown={(event) =>
                step(event, {
                  ArrowLeft: { s: clamp(shown.s - 0.02) },
                  ArrowRight: { s: clamp(shown.s + 0.02) },
                  ArrowUp: { v: clamp(shown.v + 0.02) },
                  ArrowDown: { v: clamp(shown.v - 0.02) },
                })
              }
            >
              <i style={{ left: `${shown.s * 100}%`, top: `${(1 - shown.v) * 100}%`, background: value }} />
            </div>

            <div
              className={styles.hue}
              role="slider"
              tabIndex={0}
              aria-label="Hue"
              aria-valuemin={0}
              aria-valuemax={360}
              aria-valuenow={Math.round(shown.h)}
              onPointerDown={(event) => drag(event, (x) => ({ ...shown, h: x * 359.9 }))}
              onPointerMove={(event) => drag(event, (x) => ({ ...shown, h: x * 359.9 }))}
              onKeyDown={(event) => step(event, { ArrowLeft: { h: Math.max(0, shown.h - 3) }, ArrowRight: { h: Math.min(359.9, shown.h + 3) } })}
            >
              <i style={{ left: `${shown.h / 3.6}%`, background: `hsl(${shown.h} 100% 50%)` }} />
            </div>

            <div className={styles.code}>
              <input
                aria-label="Code of the color"
                value={typed ?? value}
                maxLength={7}
                spellCheck={false}
                autoComplete="off"
                onChange={(event) => {
                  const text = event.target.value.trim().toLowerCase();
                  const color = text.startsWith("#") ? text : `#${text}`;

                  if (isHex(color)) {
                    pick(toHsv(color));
                  }

                  setTyped(event.target.value);
                }}
                onBlur={() => setTyped(null)}
              />
              {typeof window !== "undefined" && (window as EyeDropperWindow).EyeDropper && (
                <button
                  type="button"
                  aria-label="Pick a color from the screen"
                  onClick={async () => {
                    try {
                      const found = await new (window as EyeDropperWindow).EyeDropper!().open();

                      if (isHex(found.sRGBHex.toLowerCase())) {
                        pick(toHsv(found.sRGBHex.toLowerCase()));
                      }
                    } catch {
                      // Escape picks nothing
                    }
                  }}
                >
                  <svg viewBox="0 0 24 24" aria-hidden="true">
                    <path d="M13 6l5 5M4 20l1-4 9-9 3 3-9 9z" />
                  </svg>
                </button>
              )}
            </div>

            {warning && <p className={styles.warning}>{warning}</p>}

            {swatches.length > 0 && (
              <div className={styles.swatches} role="group" aria-label="Colors that are used already">
                {swatches.map((color) => (
                  <button key={color} type="button" aria-label={color} aria-pressed={color === value} style={{ background: color }} onClick={() => pick(toHsv(color))} />
                ))}
              </div>
            )}
          </div>,
          document.body,
        )}
    </>
  );
}
