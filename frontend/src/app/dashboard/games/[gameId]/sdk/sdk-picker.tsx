"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import styles from "../game.module.css";

const engines = [
  { id: "unity", label: "Unity", text: "C# for Unity games." },
  { id: "unreal", label: "Unreal", text: "C++ and Blueprints." },
  { id: "godot", label: "Godot", text: "GDScript and C#." },
];

// Which SDKs ship with the game, the Web SDK starts every client on HTTP so it keeps HTTP open everywhere
export function SdkPicker({ gameId, sdks }: { gameId: string; sdks: string[] }) {
  const router = useRouter();
  const [web, setWeb] = useState(sdks.includes("web"));
  const [failed, setFailed] = useState(false);

  async function toggle() {
    const next = !web;

    setWeb(next);
    setFailed(false);

    try {
      const response = await fetch("/api/game/sdks", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, sdks: next ? ["web"] : [] }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      router.refresh();
    } catch {
      setWeb(!next);
      setFailed(true);
    }
  }

  return (
    <section className={styles.card} aria-label="SDKs">
      <h2>SDKs</h2>
      <p className={styles.hint}>The SDKs that your game ships with.</p>

      <ul className={styles.sdkList}>
        <li className={styles.row}>
          <span>
            <b>Web SDK</b>
            <small>
              {web
                ? "On: HTTP stays open in every module, because the Web SDK starts there. A module set to Only this connection still takes HTTP."
                : "Off: a module set to Only this connection refuses HTTP too, nothing but its own connection answers."}
            </small>
          </span>

          <button className={styles.toggle} type="button" role="switch" aria-checked={web} aria-label="Web SDK" onClick={() => void toggle()}>
            <i />
          </button>
        </li>

        {engines.map((engine) => (
          <li key={engine.id} className={`${styles.row} ${styles.sdkSoon}`}>
            <span>
              <b>{engine.label}</b>
              <small>{engine.text}</small>
            </span>

            <span className={styles.accessTag}>Coming soon</span>
          </li>
        ))}
      </ul>

      {failed && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
    </section>
  );
}
