"use client";

import { useEffect, useState, type MouseEvent } from "react";

import styles from "../../game.module.css";
import { UserActions, type UserMenu } from "./user-actions";

export type Player = {
  id: string;
  email: string;
  createdAt: string;
  lastSignInAt: string | null;
  activeSessions: number;
};

type Page = {
  players: Player[];
  total: number;
  perPage: number;
  stats: { players: number; signedIn: number; newThisWeek: number };
};

const searchDelayMs = 250;
const skeletonRows = 6;
const tones = ["#ffe0d2", "#d5e9f6", "#e4dff7", "#dbf3e0", "#fbeccb", "#d6f1ee", "#f6dfe9"];
const timeSteps: [Intl.RelativeTimeFormatUnit, number][] = [
  ["year", 31536000],
  ["month", 2592000],
  ["day", 86400],
  ["hour", 3600],
  ["minute", 60],
];
const relativeTime = new Intl.RelativeTimeFormat("en", { numeric: "auto" });

function fullDate(date: string | null) {
  return date ? new Date(date).toLocaleString("en-US", { dateStyle: "medium", timeStyle: "short" }) : "Never";
}

function shortDate(date: string) {
  return new Date(date).toLocaleDateString("en-US", { dateStyle: "medium" });
}

function timeAgo(date: string | null) {
  if (!date) {
    return "Never";
  }

  const seconds = (new Date(date).getTime() - Date.now()) / 1000;

  for (const [unit, size] of timeSteps) {
    if (Math.abs(seconds) >= size) {
      return relativeTime.format(Math.round(seconds / size), unit);
    }
  }

  return "Just now";
}

// The same email always gets the same color
function toneOf(email: string) {
  const sum = [...email].reduce((total, letter) => total + letter.charCodeAt(0), 0);

  return tones[sum % tones.length];
}

export function UserList({ gameId }: { gameId: string }) {
  const [typed, setTyped] = useState("");
  const [search, setSearch] = useState("");
  const [pageNumber, setPageNumber] = useState(1);
  const [page, setPage] = useState<Page | null>(null);
  const [failed, setFailed] = useState(false);
  const [menu, setMenu] = useState<UserMenu | null>(null);
  const [version, setVersion] = useState(0);

  function openMenu(event: MouseEvent, player: Player) {
    event.preventDefault();
    event.stopPropagation();

    setMenu({ player, x: event.clientX, y: event.clientY });
  }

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
    const query = new URLSearchParams({ id: gameId, search, page: String(pageNumber) });

    fetch(`/api/game/players?${query}`, { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) {
          throw new Error(`Loading failed with ${response.status}`);
        }

        setPage((await response.json()) as Page);
        setFailed(false);
      })
      .catch((error: Error) => {
        if (error.name !== "AbortError") {
          setFailed(true);
        }
      });

    return () => controller.abort();
  }, [gameId, search, pageNumber, version]);

  const lastPage = page ? Math.max(Math.ceil(page.total / page.perPage), 1) : 1;

  const firstShown = page ? (pageNumber - 1) * page.perPage + 1 : 0;
  const lastShown = page ? firstShown + page.players.length - 1 : 0;

  return (
    <>
      <dl className={styles.stats}>
        <div>
          <dd>{page?.stats.players ?? "–"}</dd>
          <dt>Users</dt>
        </div>
        <div>
          <dd>{page?.stats.signedIn ?? "–"}</dd>
          <dt>Signed in</dt>
        </div>
        <div>
          <dd>{page?.stats.newThisWeek ?? "–"}</dd>
          <dt>New this week</dt>
        </div>
      </dl>

      <section className={styles.card}>
        <div className={styles.searchBox}>
          <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
            <circle cx="11" cy="11" r="7" />
            <path d="m20 20-3.5-3.5" />
          </svg>
          <input type="search" aria-label="Search by email" placeholder="Search by email" value={typed} onChange={(event) => setTyped(event.target.value)} />
        </div>

        {failed && <p className={styles.error}>Couldn&apos;t load the users. Try again.</p>}

        {!page && !failed && (
          <ul className={styles.userList} aria-hidden="true">
            {Array.from({ length: skeletonRows }, (_, index) => (
              <li key={index} className={styles.skeleton} />
            ))}
          </ul>
        )}

        {page && page.players.length === 0 && <p className={styles.none}>{search ? "No user matches this search." : "No users yet. Players show up here when they sign up."}</p>}

        {page && page.players.length > 0 && (
          <>
            <ul className={styles.userList} aria-label="Users">
              {page.players.map((player) => {
                const online = player.activeSessions > 0;

                return (
                  <li key={player.id} className={styles.userRow} onContextMenu={(event) => openMenu(event, player)}>
                    <span className={styles.avatar} style={{ background: toneOf(player.email) }} aria-hidden="true">
                      {player.email[0]?.toUpperCase()}
                    </span>

                    <span className={styles.userMain}>
                      <b>{player.email}</b>
                      <small>Joined {shortDate(player.createdAt)}</small>
                    </span>

                    <span className={styles.userSeen} title={fullDate(player.lastSignInAt)}>
                      <small>Last sign in</small>
                      {timeAgo(player.lastSignInAt)}
                    </span>

                    <span className={`${styles.status} ${online ? styles.statusOn : ""}`}>
                      <i aria-hidden="true" />
                      {online ? (player.activeSessions === 1 ? "1 session" : `${player.activeSessions} sessions`) : "Signed out"}
                    </span>

                    <button className={styles.rowMenu} type="button" aria-label={`Actions for ${player.email}`} aria-haspopup="menu" onClick={(event) => openMenu(event, player)}>
                      ⋯
                    </button>
                  </li>
                );
              })}
            </ul>

            <div className={styles.pager}>
              <span>
                {firstShown}–{lastShown} of {page.total}
              </span>

              <div>
                <button type="button" aria-label="Previous page" disabled={pageNumber === 1} onClick={() => setPageNumber(pageNumber - 1)}>
                  ←
                </button>
                <button type="button" aria-label="Next page" disabled={pageNumber >= lastPage} onClick={() => setPageNumber(pageNumber + 1)}>
                  →
                </button>
              </div>
            </div>
          </>
        )}

        <UserActions gameId={gameId} menu={menu} onClose={() => setMenu(null)} onChanged={() => setVersion(version + 1)} />
      </section>
    </>
  );
}
