"use client";

import { useCallback, useEffect, useRef, useState } from "react";

import type { Region } from "@/lib/auth";
import { closestMargin, speedOf, timePing } from "@/lib/ping";

import panel from "../../../dashboard.module.css";
import styles from "../game.module.css";

type Regions = { selected: string[]; active: string[]; available: Region[]; home: string; max: number };

const problems: Record<string, string> = {
  too_many_regions: "Your plan can't pick more regions.",
  unknown_region: "That region has no server anymore.",
};

function serversOf(region: Region) {
  if (region.healthy === 0) {
    return "Down right now";
  }

  return `${region.servers} ${region.servers === 1 ? "server" : "servers"}${region.healthy < region.servers ? `, ${region.healthy} healthy` : ""}`;
}

function healthOf(region: Region) {
  return region.healthy === 0 ? "down" : region.healthy < region.servers ? "partial" : "healthy";
}

// Rooms of the game run in the regions picked here, the plan says how many, a region that isn't picked refuses rooms
export function RoomRegions({ gameId }: { gameId: string }) {
  const [regions, setRegions] = useState<Regions | null>(null);
  const [picked, setPicked] = useState<string[]>([]);
  const [pings, setPings] = useState<Record<string, number | null>>({});
  const [problem, setProblem] = useState<string | null>(null);
  const [notice, setNotice] = useState<string | null>(null);
  const saving = useRef(Promise.resolve());
  const saved = useRef<string[]>([]);

  const load = useCallback(async () => {
    const response = await fetch(`/api/game/rooms/regions?${new URLSearchParams({ id: gameId })}`);

    if (!response.ok) {
      setProblem("Couldn't load the regions. Try again.");
      return;
    }

    const body = (await response.json()) as Regions;

    setRegions(body);
    setPicked(body.active);
    saved.current = body.active;

    for (const item of body.available) {
      if (item.probe !== null) {
        void timePing(item.probe).then((ping) => setPings((known) => ({ ...known, [item.name]: ping })));
      }
    }
  }, [gameId]);

  useEffect(() => {
    const first = window.setTimeout(() => void load(), 0);

    return () => window.clearTimeout(first);
  }, [load]);

  // The choice shows at once, saves wait for each other so the last click always wins
  function toggle(name: string) {
    const next = picked.includes(name) ? picked.filter((item) => item !== name) : [...picked, name];

    if (next.length === 0) {
      return;
    }

    setPicked(next);
    setProblem(null);
    setNotice(null);

    saving.current = saving.current.then(async () => {
      try {
        const response = await fetch("/api/game/rooms/regions", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ gameId, regions: next }),
        });

        const body = (await response.json().catch(() => null)) as { active?: string[]; error?: string } | null;

        if (!response.ok || !body?.active) {
          throw new Error(body?.error ?? "");
        }

        saved.current = body.active;
        setNotice("Saved.");
      } catch (error) {
        setPicked(saved.current);
        setProblem(problems[(error as Error).message] ?? "Couldn't save that. Try again.");
      }
    });
  }

  if (!regions) {
    return problem ? <p className={styles.error}>{problem}</p> : null;
  }

  const measured = Object.entries(pings)
    .filter((entry): entry is [string, number] => entry[1] !== null)
    .sort((first, second) => first[1] - second[1]);
  const closest = measured.length > 1 && measured[1][1] - measured[0][1] >= closestMargin ? measured[0][0] : null;
  const full = picked.length >= regions.max;

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <h2>Room regions</h2>
        <small className={styles.regionCount} role="status">
          {notice ?? `${picked.length} of ${regions.max}`}
        </small>
      </div>

      <p className={styles.hint}>
        Rooms open only in these regions, from the panel, from Luau, by matching or by players. The SDK sends a player to the closest one. Your plan picks up to {regions.max}{" "}
        {regions.max === 1 ? "region" : "regions"}.
      </p>

      <div className={`${panel.regions} ${styles.roomRegions}`}>
        <div role="group" aria-label="Room regions">
          {regions.available.map((item) => {
            const on = picked.includes(item.name);

            return (
              <button
                key={item.name}
                type="button"
                role="checkbox"
                aria-checked={on}
                disabled={(!on && (full || item.healthy === 0)) || (on && picked.length === 1)}
                data-health={healthOf(item)}
                title={!on && full ? "Your plan can't pick more regions" : on && picked.length === 1 ? "Rooms need one region" : undefined}
                onClick={() => toggle(item.name)}
              >
                <span className={panel.regionText}>
                  <span className={panel.regionName}>
                    <b>{item.name || "This server"}</b>
                    {item.probe !== null && (
                      <em className={panel.ping} data-speed={pings[item.name] ? speedOf(pings[item.name] as number) : undefined} title="Time to a server of this region from here">
                        {item.name in pings ? (pings[item.name] === null ? "no answer" : `${pings[item.name]} ms`) : "··· ms"}
                      </em>
                    )}
                  </span>
                  {closest === item.name && <span className={panel.closest}>Closest to you</span>}
                  <small>
                    <i className={panel.dot} aria-hidden="true" />
                    {item.name === regions.home && item.healthy > 0 ? "Home of the game" : serversOf(item)}
                  </small>
                </span>
                <span className={panel.check} aria-hidden="true">
                  <svg viewBox="0 0 24 24" width="12" height="12" fill="none" stroke="currentColor" strokeWidth="3.2" strokeLinecap="round" strokeLinejoin="round">
                    <path d="m5 12.5 4.5 4.5L19 7.5" />
                  </svg>
                </span>
              </button>
            );
          })}
        </div>
      </div>

      {problem && <p className={styles.error}>{problem}</p>}
    </section>
  );
}
