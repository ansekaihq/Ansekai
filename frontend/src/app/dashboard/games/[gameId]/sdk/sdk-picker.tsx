"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import styles from "../game.module.css";

const engines = [
  { id: "unreal", label: "Unreal", text: "C++ and Blueprints.", state: "Coming soon" },
];

const kinds = [
  {
    id: "web",
    label: "Web SDK",
    on: "On: HTTP stays open in every module, because the Web SDK starts there. A module set to Only this connection still takes HTTP.",
    off: "Off: a module set to Only this connection refuses HTTP too, nothing but its own connection answers.",
  },
  {
    id: "native",
    label: "Native SDK",
    on: "On: C and C++ games on Windows, macOS, Linux, Android and iOS. It follows the connection of each module from its first answer, so it keeps nothing else open.",
    off: "Off: turn it on when your game ships the native SDK, it changes no setting of a module.",
  },
  {
    id: "godot",
    label: "Godot",
    on: "On: the plugin for Godot 4.5 and newer answers, in GDScript and C#.",
    off: "Off: every call of the Godot plugin is refused with sdk_off. The plugin names itself in each call, which keeps it out by mistake, not on purpose: the game key is what lets a client in.",
  },
  {
    id: "unity",
    label: "Unity",
    on: "On: the package for Unity 2021.3 and newer answers on Windows, macOS, Linux, Android and iOS.",
    off: "Off: every call of the Unity package is refused with sdk_off. The package names itself in each call, which keeps it out by mistake, not on purpose: the game key is what lets a client in.",
  },
  {
    id: "unity-webgl",
    label: "Unity WebGL",
    on: "On: WebGL builds of Unity answer. They run in a browser and start on HTTP like the Web SDK, so HTTP stays open in every module.",
    off: "Off: every call of a WebGL build is refused with sdk_off, the other platforms of the Unity package go on. The build names itself in each HTTP call, the game key is what lets a client in.",
  },
];

// Which SDKs ship with the game, the Web SDK and WebGL builds of Unity start every client on HTTP so they keep HTTP open everywhere
export function SdkPicker({ gameId, sdks }: { gameId: string; sdks: string[] }) {
  const router = useRouter();
  const [chosen, setChosen] = useState(sdks);
  const [failed, setFailed] = useState(false);

  async function toggle(id: string) {
    const before = chosen;
    const next = chosen.includes(id) ? chosen.filter((sdk) => sdk !== id) : [...chosen, id];

    setChosen(next);
    setFailed(false);

    try {
      const response = await fetch("/api/game/sdks", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, sdks: next }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      router.refresh();
    } catch {
      setChosen(before);
      setFailed(true);
    }
  }

  return (
    <section className={styles.card} aria-label="SDKs">
      <h2>SDKs</h2>
      <p className={styles.hint}>The SDKs that your game ships with.</p>

      <ul className={styles.sdkList}>
        {kinds.map((kind) => {
          const on = chosen.includes(kind.id);

          return (
            <li key={kind.id} className={styles.row}>
              <span>
                <b>{kind.label}</b>
                <small>{on ? kind.on : kind.off}</small>
              </span>

              <button className={styles.toggle} type="button" role="switch" aria-checked={on} aria-label={kind.label} onClick={() => void toggle(kind.id)}>
                <i />
              </button>
            </li>
          );
        })}

        {engines.map((engine) => (
          <li key={engine.id} className={`${styles.row} ${styles.sdkSoon}`}>
            <span>
              <b>{engine.label}</b>
              <small>{engine.text}</small>
            </span>

            <span className={styles.accessTag}>{engine.state}</span>
          </li>
        ))}
      </ul>

      {failed && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
    </section>
  );
}
