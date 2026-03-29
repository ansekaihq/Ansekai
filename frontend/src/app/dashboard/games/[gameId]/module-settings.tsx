"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import type { ModuleProtocol } from "@/lib/auth";

import styles from "./game.module.css";

type ModuleSettingsProps = {
  gameId: string;
  module: string;
  protocol: ModuleProtocol;
};

const protocols: { id: ModuleProtocol; label: string }[] = [
  { id: "tcp", label: "TCP" },
  { id: "udp", label: "UDP" },
];

// Every module page ends with these settings
export function ModuleSettings({ gameId, module, protocol }: ModuleSettingsProps) {
  const router = useRouter();
  const [selected, setSelected] = useState(protocol);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState(false);

  async function choose(next: ModuleProtocol) {
    const previous = selected;

    setSelected(next);
    setPending(true);
    setError(false);

    try {
      const response = await fetch("/api/game/module", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, module, protocol: next }),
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

      <div className={styles.row}>
        <span>
          <b>Protocol</b>
          <small>TCP is live today. UDP is saved and starts working when the UDP connection ships.</small>
        </span>

        <div className={styles.segments} role="group" aria-label="Protocol">
          {protocols.map((item) => (
            <button key={item.id} type="button" aria-pressed={item.id === selected} disabled={pending} onClick={() => item.id !== selected && choose(item.id)}>
              {item.label}
            </button>
          ))}
        </div>
      </div>

      {error && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
    </section>
  );
}
