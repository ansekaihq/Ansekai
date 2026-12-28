"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { Empty } from "@/components/ui/empty";
import type { DataAccess } from "@/lib/auth";
import { playerName, timeAgo, toneOf, typeOf } from "@/lib/format";

import styles from "../game.module.css";
import { ValueEditor, type Editing } from "../value-editor";

type Player = { id: string; email: string; createdAt: string; lastSignInAt: string | null }; // email is named for a guest when it arrives

type Page = { players: Player[]; total: number; perPage: number; search: string }; // It belongs to a search, the next one has its answer later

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

function Search({ label, value, onChange }: { label: string; value: string; onChange: (value: string) => void }) {
  return (
    <div className={styles.searchBox}>
      <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
        <circle cx="11" cy="11" r="7" />
        <path d="m20 20-3.5-3.5" />
      </svg>
      <input type="search" aria-label={label} placeholder={label} value={value} onChange={(event) => onChange(event.target.value)} />
    </div>
  );
}

export function DataBrowser({ gameId }: { gameId: string }) {
  const [typed, setTyped] = useState("");
  const [search, setSearch] = useState("");
  const [pageNumber, setPageNumber] = useState(1);
  const [page, setPage] = useState<Page | null>(null);
  const [chosen, setChosen] = useState<Player | null>(null);
  const [loaded, setLoaded] = useState<{ playerId: string; entries: Entry[] } | null>(null);
  const [filter, setFilter] = useState("");
  const [failed, setFailed] = useState(false);
  const [editing, setEditing] = useState<Editing | null>(null);
  const [version, setVersion] = useState(0);

  // The first player opens by itself, an empty half of the screen says nothing
  const player = chosen ?? page?.players[0] ?? null;
  const playerId = player?.id;
  const entries = loaded && loaded.playerId === playerId ? loaded.entries : null;
  const shown = entries?.filter((entry) => entry.key.toLowerCase().includes(filter.trim().toLowerCase())) ?? [];
  const lastPage = page ? Math.max(Math.ceil(page.total / page.perPage), 1) : 1;

  // Waits for a pause, so typing doesn't send a request for every letter
  useEffect(() => {
    const timer = window.setTimeout(() => {
      setSearch(typed.trim());
      setPageNumber(1);
    }, searchDelayMs);

    return () => window.clearTimeout(timer);
  }, [typed]);

  useEffect(() => {
    const controller = new AbortController();

    fetch(`/api/game/players?${new URLSearchParams({ id: gameId, search, page: String(pageNumber) })}`, { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) {
          throw new Error(`Loading failed with ${response.status}`);
        }

        const answer = (await response.json()) as Omit<Page, "search">;

        setPage({ ...answer, search, players: answer.players.map((player) => ({ ...player, email: playerName(player) })) });
        setFailed(false);
      })
      .catch((error: Error) => {
        if (error.name !== "AbortError") {
          setFailed(true);
        }
      });

    return () => controller.abort();
  }, [gameId, search, pageNumber]);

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

  // Two empty halves beside each other say less than one place that tells what comes
  if (page?.total === 0 && page.search === "" && search === "" && typed === "") {
    return (
      <Empty
        card
        icon={
          <>
            <circle cx="9" cy="8" r="3.500" />
            <path d="M3 19c.5-3.500 3-5 6-5s5.500 1.500 6 5M16 5a3 3 0 010 6M17.500 14.500c2 .5 3.200 2 3.500 4.500" />
          </>
        }
        title="No players yet"
        action={
          <Link href={`/dashboard/games/${gameId}/sdk`}>Connect your game</Link>
        }
      >
        Everybody who signs up or plays as a guest shows up here, with what your game saved for them.
      </Empty>
    );
  }

  return (
    <div className={styles.dataShell}>
      <aside className={styles.dataPlayers} aria-label="Players">
        <Search label="Search by email" value={typed} onChange={setTyped} />

        {page?.players.length === 0 && page.search !== "" && <p className={styles.hint}>No player matches this search.</p>}

        <ul className={styles.playerList}>
          {page?.players.map((item) => (
            <li key={item.id}>
              <button
                type="button"
                aria-pressed={item.id === playerId}
                onClick={() => {
                  setChosen(item);
                  setFilter("");
                }}
              >
                <span className={styles.smallAvatar} style={{ background: toneOf(item.email) }} aria-hidden="true">
                  {item.email[0]?.toUpperCase()}
                </span>
                <span>
                  <b>{item.email}</b>
                  <small>Seen {timeAgo(item.lastSignInAt).toLowerCase()}</small>
                </span>
              </button>
            </li>
          ))}
        </ul>

        {page && lastPage > 1 && (
          <div className={styles.pager}>
            <span>
              {pageNumber} of {lastPage}
            </span>

            <div>
              <button type="button" aria-label="Previous page" disabled={pageNumber === 1} onClick={() => setPageNumber(pageNumber - 1)}>
                <Arrow />
              </button>
              <button type="button" aria-label="Next page" disabled={pageNumber >= lastPage} onClick={() => setPageNumber(pageNumber + 1)}>
                <Arrow to="right" />
              </button>
            </div>
          </div>
        )}
      </aside>

      <section className={styles.dataMain} aria-label="Saved data">
        {player && (
          <>
            <div className={styles.dataHero}>
              <span className={styles.avatar} style={{ background: toneOf(player.email) }} aria-hidden="true">
                {player.email[0]?.toUpperCase()}
              </span>

              <div>
                <h2>{player.email}</h2>
                <p>
                  {entries ? `${entries.length} of 100 keys` : "Loading"} · Joined {timeAgo(player.createdAt).toLowerCase()}
                </p>
              </div>
            </div>

            <div className={styles.dataTools}>
              <Search label="Filter keys" value={filter} onChange={setFilter} />
              <button className={styles.addRule} type="button" onClick={() => setEditing({ start: "" })}>
                + Add key
              </button>
            </div>

            {entries?.length === 0 && (
              <Empty
                icon={
                  <>
                    <ellipse cx="12" cy="6" rx="7" ry="3" />
                    <path d="M5 6v12c0 1.700 3.100 3 7 3s7-1.300 7-3V6M5 12c0 1.700 3.100 3 7 3s7-1.300 7-3" />
                  </>
                }
                title="Nothing saved yet"
              >
                What your game or your plugins save for this player shows up here. You can add a key yourself too.
              </Empty>
            )}
            {entries && entries.length > 0 && shown.length === 0 && <p className={styles.none}>No key matches this filter.</p>}

            {shown.length > 0 && (
              <>
                <div className={styles.keyHead} aria-hidden="true">
                  <span>Key</span>
                  <span>Type</span>
                  <span>Value</span>
                  <span>Access</span>
                  <span>Updated</span>
                </div>

                <ul className={styles.keyTable} aria-label="Saved keys">
                  {shown.map((entry) => (
                    <li key={entry.key}>
                      <button className={styles.keyRow} type="button" onClick={() => setEditing({ name: entry.key, value: entry.value, version: entry.version })}>
                        <code>{entry.key}</code>
                        <span className={styles.typeTag}>{typeOf(entry.value)}</span>
                        <code>{JSON.stringify(entry.value)}</code>
                        <span className={accessStyle[entry.access]}>{entry.access}</span>
                        <small>{timeAgo(entry.updatedAt)}</small>
                      </button>
                    </li>
                  ))}
                </ul>
              </>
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
