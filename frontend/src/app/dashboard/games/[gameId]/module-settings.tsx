"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import type { ModuleDelivery } from "@/lib/auth";
import { deliveries, gameModules } from "@/lib/modules";

import styles from "./game.module.css";

type ModuleSettingsProps = {
  gameId: string;
  module: string;
  delivery: ModuleDelivery;
};

// Every module page ends with these settings
export function ModuleSettings({ gameId, module, delivery }: ModuleSettingsProps) {
  const router = useRouter();
  const [selected, setSelected] = useState(delivery);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState(false);

  const allowed = gameModules.find((item) => item.id === module)?.deliveries ?? [];

  async function choose(next: ModuleDelivery) {
    const previous = selected;

    setSelected(next);
    setPending(true);
    setError(false);

    try {
      const response = await fetch("/api/game/module", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, module, delivery: next }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      router.refresh();
    } catch {
      setSelected(previous);
      setError(true);
    }

    setPending(false);
  }

  return (
    <section className={styles.card}>
      <h2>Settings</h2>
      <p className={styles.hint}>Delivery: how messages of this module travel. It takes effect with the realtime connection, HTTP requests always arrive.</p>

      <div className={styles.deliveries} role="radiogroup" aria-label="Delivery">
        {deliveries.map((item) => {
          const open = allowed.includes(item.id);

          return (
            <button key={item.id} type="button" role="radio" aria-checked={item.id === selected} disabled={!open || pending} onClick={() => item.id !== selected && choose(item.id)}>
              <b>{item.label}</b>
              <small>{open ? item.text : "Not available for this module."}</small>
            </button>
          );
        })}
      </div>

      {error && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
    </section>
  );
}
