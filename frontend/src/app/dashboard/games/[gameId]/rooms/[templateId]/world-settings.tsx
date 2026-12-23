"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import { Select } from "@/components/ui/select";

import styles from "../../game.module.css";
import type { World } from "../../worlds/world-list";

export type TemplateWorld = { id: string; name: string; version: number; liveVersion: number | null } | null;

// The world of a template, the suspicion that kicks a player and how far a player sees synced objects, saved at once like the connection
export function WorldSettings({
  gameId,
  templateId,
  world,
  kickSuspicion,
  interestRadius,
  onSaved,
}: {
  gameId: string;
  templateId: string;
  world: TemplateWorld;
  kickSuspicion: number | null;
  interestRadius: number | null;
  onSaved: (world: TemplateWorld, kickSuspicion: number | null, interestRadius: number | null) => void;
}) {
  const [worlds, setWorlds] = useState<World[]>([]);
  const [problem, setProblem] = useState<string | null>(null);

  useEffect(() => {
    void (async () => {
      const response = await fetch(`/api/game/worlds?id=${gameId}`);

      if (response.ok) {
        setWorlds((await response.json()).worlds);
      }
    })();
  }, [gameId]);

  async function save(change: { worldId?: string | null; kickSuspicion?: number | null; interestRadius?: number | null }) {
    setProblem(null);

    const response = await fetch("/api/game/rooms/templates/save", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ gameId, templateId, ...change }),
    });

    if (!response.ok) {
      setProblem("It couldn't be saved.");
      return;
    }

    const picked = change.worldId === undefined ? world : change.worldId === null ? null : worlds.find((item) => item.id === change.worldId);

    onSaved(
      picked ? { id: picked.id, name: picked.name, version: picked.version, liveVersion: picked.id === world?.id ? world.liveVersion : null } : null,
      change.kickSuspicion === undefined ? kickSuspicion : change.kickSuspicion,
      change.interestRadius === undefined ? interestRadius : change.interestRadius,
    );
  }

  return (
    <section className={styles.sideCard}>
      <div className={styles.cardHead}>
        <h2>World</h2>
        {world && (
          <Link className={styles.quietButton} href={`/dashboard/games/${gameId}/worlds/${world.id}`} data-iris="off">
            View
          </Link>
        )}
      </div>

      <Select
        label="World"
        value={world?.id ?? ""}
        options={[{ value: "", label: "No world" }, ...worlds.filter((item) => item.version > 0).map((item) => ({ value: item.id, label: `${item.name} · v${item.version}` }))]}
        onChange={(value) => void save({ worldId: value || null })}
      />

      <p className={`${styles.hint} ${styles.worldSource}`}>
        {!world
          ? "Rooms open without a world, synced objects move without a check of their way."
          : world.liveVersion === null
            ? `Publish to open rooms with ${world.name}, the version it has then stays with the version of the template.`
            : world.liveVersion < world.version
              ? `Rooms open with v${world.liveVersion} of ${world.name}. v${world.version} comes with the next publish.`
              : `Rooms open with v${world.liveVersion} of ${world.name}, the server checks every move of a synced object against it.`}
      </p>

      {world && (
        <>
          <label className={styles.roomCheck}>
            <input type="checkbox" checked={kickSuspicion !== null} onChange={(event) => void save({ kickSuspicion: event.target.checked ? 0.9 : null })} />
            <span>Kick a player whose suspicion reaches</span>
          </label>

          {kickSuspicion !== null && (
            <label className={styles.roomField}>
              <span>Suspicion, 0 to 1</span>
              <input
                type="number"
                min={0.05}
                max={0.99}
                step={0.05}
                value={kickSuspicion}
                onChange={(event) => {
                  const value = event.target.valueAsNumber;

                  if (value > 0 && value < 1) {
                    void save({ kickSuspicion: value });
                  }
                }}
              />
            </label>
          )}

          <p className={styles.hint}>Every move through a wall, inside one, too fast or a jump adds to the suspicion of a player, it fades with time. The code of the room hears each one in ansekai.on(&quot;cheat&quot;).</p>
        </>
      )}

      <label className={styles.roomCheck}>
        <input type="checkbox" checked={interestRadius !== null} onChange={(event) => void save({ interestRadius: event.target.checked ? 50 : null })} />
        <span>Send each player only the synced objects near its own</span>
      </label>

      {interestRadius !== null && (
        <label className={styles.roomField}>
          <span>Within meters</span>
          <input
            type="number"
            min={1}
            max={10000}
            step={5}
            value={interestRadius}
            onChange={(event) => {
              const value = event.target.valueAsNumber;

              if (value >= 1 && value <= 10000) {
                void save({ interestRadius: value });
              }
            }}
          />
        </label>
      )}

      {interestRadius !== null && (
        <p className={styles.hint}>An object that comes this near is made on the screen of a player, one that goes further away is taken away. Less to send, and no player sees what is behind the walls far from it. A player without an object sees nothing, the code of the room lets one watch with ansekai.room.spectate.</p>
      )}

      {problem && <p className={styles.error}>{problem}</p>}
    </section>
  );
}
