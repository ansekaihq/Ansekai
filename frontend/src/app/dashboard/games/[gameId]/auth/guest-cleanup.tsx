"use client";

import { useRouter } from "next/navigation";
import { useEffect, useState } from "react";

import styles from "../game.module.css";

type GuestCleanupProps = {
  gameId: string;
  days: number; // 0 keeps guests for good
};

const minDays = 30;
const maxDays = 3650;
const suggestedDays = 180;

// Guests nobody can come back to pile up: a player who tried the game once, cleared the browser or deleted the app
export function GuestCleanup({ gameId, days: savedDays }: GuestCleanupProps) {
  const router = useRouter();
  const [on, setOn] = useState(savedDays > 0);
  const [days, setDays] = useState(savedDays > 0 ? savedDays : suggestedDays);
  const [counted, setCounted] = useState<{ days: number; guests: number } | null>(null);
  const [pending, setPending] = useState(false);
  const [status, setStatus] = useState<"saved" | "failed" | null>(null);

  const valid = Number.isInteger(days) && days >= minDays && days <= maxDays;
  const changed = on ? days !== savedDays : savedDays !== 0;
  const idle = on && valid && counted?.days === days ? counted.guests : null; // A count of other days is old

  // How many would go with these days, shown before the cleanup is saved
  useEffect(() => {
    if (!on || !valid) {
      return;
    }

    const controller = new AbortController();
    const timer = setTimeout(async () => {
      try {
        const response = await fetch(`/api/game/idle-guests?id=${encodeURIComponent(gameId)}&days=${days}`, { signal: controller.signal });

        if (response.ok) {
          setCounted({ days, guests: ((await response.json()) as { guests: number }).guests });
        }
      } catch {
        // A count that didn't come leaves the last one out, the save still works
      }
    }, 300);

    return () => {
      clearTimeout(timer);
      controller.abort();
    };
  }, [gameId, on, days, valid]);

  async function save() {
    setPending(true);
    setStatus(null);

    try {
      const response = await fetch("/api/game/guest-cleanup", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, days: on ? days : 0 }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      setStatus("saved");
      router.refresh();
    } catch {
      setStatus("failed");
    }

    setPending(false);
  }

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <h2>Guest cleanup</h2>
      </div>

      <p className={styles.hint}>
        Delete guests nobody saw for a while, with their saves and files. Only guests go, a player who added an email stays. A guest that plays is seen again, so only guests nobody can come back to go.
      </p>

      <div className={styles.row}>
        <span>
          <b>Delete idle guests</b>
          <small>{on ? "Checked every hour." : "Guests stay for good."}</small>
        </span>

        <button
          className={styles.toggle}
          type="button"
          role="switch"
          aria-checked={on}
          aria-label="Delete idle guests"
          onClick={() => {
            setOn(!on);
            setStatus(null);
          }}
        >
          <i />
        </button>
      </div>

      <div className={`${styles.reveal} ${on ? styles.revealOpen : ""}`}>
        <div>
          <label className={styles.days}>
            <span>Not seen for</span>
            <input
              type="number"
              min={minDays}
              max={maxDays}
              value={days}
              onChange={(event) => {
                setDays(event.target.valueAsNumber);
                setStatus(null);
              }}
            />
            <span>days</span>
            <small>{valid ? (idle === null ? "Counting..." : `${idle} ${idle === 1 ? "guest goes" : "guests go"} with this now.`) : `Use ${minDays} to ${maxDays} days.`}</small>
          </label>
        </div>
      </div>

      {on && changed && idle !== null && idle > 0 && <p className={styles.warning}>Saving deletes {idle === 1 ? "this guest" : `these ${idle} guests`} within the hour. It can&apos;t be undone.</p>}

      <div className={styles.tokenSave}>
        <button className="button" type="button" disabled={pending || !changed || (on && !valid)} onClick={save}>
          {pending ? "Saving..." : "Save cleanup"}
        </button>

        <span role="status">
          {status === "saved" && <span className={styles.ok}>Saved.</span>}
          {status === "failed" && <span className={styles.error}>Couldn&apos;t save that. Try again.</span>}
        </span>
      </div>
    </section>
  );
}
