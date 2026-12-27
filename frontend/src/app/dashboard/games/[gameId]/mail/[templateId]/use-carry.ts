import { useCallback, useEffect, useRef, useState, type PointerEvent } from "react";

import type { PartType } from "../templates";
import { mostBeside, type Draft, type Spot } from "./draft";

export type Carried = { type: PartType; key: number | null }; // Without a key it is a new one
export type Line = { left: number; top: number; width: number; height: number }; // Where it would go, from the corner of the mail
export type Carry = Carried & { x: number; y: number; spot: Spot | null; line: Line | null };

const starts = 5; // Points a hand moves before a press is a drag
const near = 60; // Points around the mail that still count
const thick = 4;

// The place under the hand: over a part between two rows, at the side of a part beside it
function aim(mail: HTMLElement, rows: Draft["rows"], x: number, y: number, key: number | null): { spot: Spot; line: Line } | null {
  const around = mail.getBoundingClientRect();

  if (x < around.left - near || x > around.right + near || y < around.top - near || y > around.bottom + near) {
    return null;
  }

  const line = (left: number, top: number, width: number, height: number): Line => ({ left: left - around.left, top: top - around.top, width, height });
  const lines = [...mail.querySelectorAll<HTMLElement>("[data-row]")];

  for (const [index, row] of lines.entries()) {
    const box = row.getBoundingClientRect();

    if (y < box.top || y > box.bottom) {
      continue;
    }

    const others = rows[index]?.filter((part) => part.key !== key).length ?? 0;
    const alone = rows[index]?.length === 1 && rows[index][0].key === key;

    if (others < mostBeside && !alone) {
      for (const [column, part] of [...row.querySelectorAll<HTMLElement>("[data-part]")].entries()) {
        const place = part.getBoundingClientRect();
        const side = Math.min(90, place.width * 0.24);
        const mirrored = getComputedStyle(row).direction === "rtl";

        if (x >= place.left - 40 && x < place.left + side) {
          return { spot: { row: index, column: mirrored ? column + 1 : column }, line: line(place.left - 9, place.top, thick, place.height) };
        }

        if (x > place.right - side && x <= place.right + 40) {
          return { spot: { row: index, column: mirrored ? column : column + 1 }, line: line(place.right + 5, place.top, thick, place.height) };
        }
      }
    }

    const below = y > box.top + box.height / 2;

    return { spot: { at: below ? index + 1 : index }, line: line(box.left, (below ? box.bottom : box.top) - thick / 2, box.width, thick) };
  }

  const first = lines[0]?.getBoundingClientRect();
  const last = lines.at(-1)?.getBoundingClientRect();

  if (!first || !last) {
    return { spot: { at: 0 }, line: line(around.left + 32, around.top + 32, around.width - 64, thick) };
  }

  return y < first.top ? { spot: { at: 0 }, line: line(first.left, first.top - thick / 2, first.width, thick) } : { spot: { at: lines.length }, line: line(last.left, last.bottom - thick / 2, last.width, thick) };
}

// Carry a part with the hand, from the list or inside of the mail. A press that doesn't move is a click
export function useCarry(mail: React.RefObject<HTMLElement | null>, rows: Draft["rows"], onDrop: (carried: Carried, spot: Spot) => void, onClick: (carried: Carried) => void) {
  const [carry, setCarry] = useState<Carry | null>(null);
  const latest = useRef({ rows, onDrop, onClick });
  const stop = useRef<(() => void) | null>(null);

  useEffect(() => {
    latest.current = { rows, onDrop, onClick };
  });

  useEffect(() => () => stop.current?.(), []);

  const start = useCallback(
    (event: PointerEvent, carried: Carried) => {
      if (event.button !== 0) {
        return;
      }

      event.preventDefault();
      stop.current?.();

      const from = { x: event.clientX, y: event.clientY };
      let now: Carry | null = null;

      const move = (moved: globalThis.PointerEvent) => {
        if (!now && Math.hypot(moved.clientX - from.x, moved.clientY - from.y) < starts) {
          return;
        }

        const found = mail.current ? aim(mail.current, latest.current.rows, moved.clientX, moved.clientY, carried.key) : null;

        now = { ...carried, x: moved.clientX, y: moved.clientY, spot: found?.spot ?? null, line: found?.line ?? null };
        setCarry(now);
      };
      const end = () => {
        removeEventListener("pointermove", move);
        removeEventListener("pointerup", up);
        removeEventListener("pointercancel", end);
        removeEventListener("keydown", escape, true);
        stop.current = null;
        setCarry(null);
      };
      const up = () => {
        const last = now;

        end();

        if (!last) {
          latest.current.onClick(carried);
        } else if (last.spot) {
          latest.current.onDrop(carried, last.spot);
        }
      };
      const escape = (pressed: globalThis.KeyboardEvent) => {
        if (pressed.key === "Escape") {
          pressed.stopPropagation();
          end();
        }
      };

      addEventListener("pointermove", move);
      addEventListener("pointerup", up);
      addEventListener("pointercancel", end);
      addEventListener("keydown", escape, true);
      stop.current = end;
    },
    [mail],
  );

  return { carry, start };
}
