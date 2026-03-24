"use client";

import { useEffect, useState } from "react";

import type { DataAccess } from "@/lib/auth";

import styles from "../game.module.css";
import { ValueEditor, type Editing } from "../value-editor";

type Player = { id: string; email: string };

export type Entry = {
  key: string;
  value: unknown;
  version: number;
  updatedAt: string;
  access: DataAccess;
};

const searchDelayMs = 250;

const accessStyle: Record<DataAccess, string> = {
  private: styles.accessTag,
  public: `${styles.accessTag} ${styles.accessPublic}`,
  server: `${styles.accessTag} ${styles.accessServer}`,
};

export function DataBrowser({ gameId }: { gameId: string }) {
  const [typed, setTyped] = useState("");
  const [search, setSearch] = useState("");
  const [players, setPlayers] = useState<Player[] | null>(null);
  const [player, setPlayer] = useState<Player | null>(null);
  const [loaded, setLoaded] = useState<{ playerId: string; entries: Entry[] } | null>(null);
  const [failed, setFailed] = useState(false);
  const [editing, setEditing] = useState<Editing | null>(null);
  const [version, setVersion] = useState(0);

  const playerId = player?.id;
  const entries = loaded && loaded.playerId === playerId ? loaded.entries : null;

  // Waits for a pause, so typing doesn't send a request for every letter
  useEffect(() => {
    const timer = window.setTimeout(() => setSearch(typed.trim()), searchDelayMs);

    return () => window.clearTimeout(timer);
  }, [typed]);

  useEffect(() => {
    const controller = new AbortController();

    fetch(`/api/game/players?${new URLSearchParams({ id: gameId, search })}`, { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) {
          throw new Error(`Loading failed with ${response.status}`);
        }

        setPlayers(((await response.json()) as { players: Player[] }).players);
        setFailed(false);
      })
      .catch((error: Error) => {
        if (error.name !== "AbortError") {
          setFailed(true);
        }
      });

    return () => controller.abort();
  }, [gameId, search]);

  useEffect(() => {
    if (!playerId) {
      return;
    }

    const controller = new AbortController();

    fetch(`/api/game/data?${new URLSearchParams({ id: gameId, playerId })}`, { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) {
          throw new Error(`Loading failed with ${response.status}`);
        }

        setLoaded({ playerId, entries: ((await response.json()) as { entries: Entry[] }).entries });
        setFailed(false);
      })
      .catch((error: Error) => {
        if (error.name !== "AbortError") {
          setFailed(true);
        }
      });

    return () => controller.abort();
  }, [gameId, playerId, version]);

  return (
    <div className={styles.dataGrid}>
      <section className={styles.card}>
        <div className={styles.searchBox}>
          <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
            <circle cx="11" cy="11" r="7" />
            <path d="m20 20-3.5-3.5" />
          </svg>
          <input type="search" aria-label="Search by email" placeholder="Search by email" value={typed} onChange={(event) => setTyped(event.target.value)} />
        </div>

        {players?.length === 0 && <p className={styles.none}>{search ? "No user matches this search." : "No users yet."}</p>}

        {players && players.length > 0 && (
          <ul className={styles.playerPick} aria-label="Players">
            {players.map((item) => (
              <li key={item.id}>
                <button type="button" aria-pressed={item.id === playerId} onClick={() => setPlayer(item)}>
                  <b>{item.email}</b>
                </button>
              </li>
            ))}
          </ul>
        )}
      </section>

      <section className={styles.card}>
        {!player && <p className={styles.none}>Pick a player to see what is saved.</p>}

        {player && (
          <>
            <div className={styles.cardHead}>
              <h2>{player.email}</h2>
              <button className={styles.addRule} type="button" onClick={() => setEditing({ start: "" })}>
                + Add key
              </button>
            </div>

            {entries?.length === 0 && <p className={styles.none}>Nothing is saved for this player yet.</p>}

            {entries && entries.length > 0 && (
              <ul className={styles.playerPick} aria-label="Saved keys">
                {entries.map((entry) => (
                  <li key={entry.key}>
                    <button className={styles.dataRow} type="button" onClick={() => setEditing({ name: entry.key, value: entry.value, version: entry.version })}>
                      <code>{entry.key}</code>
                      <code>{JSON.stringify(entry.value)}</code>
                      <span className={accessStyle[entry.access]}>{entry.access}</span>
                    </button>
                  </li>
                ))}
              </ul>
            )}
          </>
        )}

        {failed && <p className={styles.error}>Couldn&apos;t load that. Try again.</p>}

        {player && editing && (
          <ValueEditor
            endpoint="/api/game/data"
            target={{ gameId, playerId: player.id }}
            field="key"
            placeholder="gold"
            editing={editing}
            onClose={() => setEditing(null)}
            onChanged={() => setVersion(version + 1)}
          />
        )}
      </section>
    </div>
  );
}
