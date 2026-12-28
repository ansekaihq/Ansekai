"use client";

import Link from "next/link";
import { useEffect, useState, type MouseEvent } from "react";

import { Arrow } from "@/components/ui/arrow";
import { Empty } from "@/components/ui/empty";
import { MoreIcon } from "@/components/ui/more-icon";
import { playerName, timeAgo, toneOf } from "@/lib/format";

import styles from "../../game.module.css";
import { UserActions, type UserMenu } from "./user-actions";

export type Player = {
  id: string;
  email: string; // A guest gets a name made from its id here
  guest: boolean;
  google: boolean; // Signs in with Google
  verified?: boolean; // Proved the email. A server of an older version says nothing about it
  createdAt: string;
  lastSignInAt: string | null;
  activeSessions: number;
};

type Page = {
  search: string; // It belongs to a search, the next one has its answer later
  players: Player[];
  total: number;
  perPage: number;
  stats: { players: number; signedIn: number; newThisWeek: number };
};

const searchDelayMs = 250;
const skeletonRows = 6;

function fullDate(date: string | null) {
  return date ? new Date(date).toLocaleString("en-US", { dateStyle: "medium", timeStyle: "short" }) : "Never";
}

function shortDate(date: string) {
  return new Date(date).toLocaleDateString("en-US", { dateStyle: "medium" });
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

        const answer = (await response.json()) as Omit<Page, "players" | "search"> & { players: (Omit<Player, "email"> & { email: string | null })[] };

        // A guest has no email, the list names it by the start of its id
        setPage({ ...answer, search, players: answer.players.map((player) => ({ ...player, email: playerName(player) })) });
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

        {page && page.players.length === 0 && (page.total > 0 || page.search !== "") && <p className={styles.none}>{page.search ? "No user matches this search." : "Nobody is left on this page."}</p>}

        {page && page.total === 0 && page.search === "" && (
          <Empty
            icon={
              <>
                <circle cx="9" cy="8" r="3.500" />
                <path d="M3 19c.5-3.500 3-5 6-5s5.500 1.500 6 5M16 5a3 3 0 010 6M17.500 14.500c2 .5 3.200 2 3.500 4.500" />
              </>
            }
            title="No users yet"
            action={
              <Link href={`/dashboard/games/${gameId}/sdk`}>
                Connect your game
              </Link>
            }
          >
            Players show up here when they sign up or play as a guest.
          </Empty>
        )}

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
                      <small>
                        Joined {shortDate(player.createdAt)}
                        {player.google && " · Google"}
                        {player.verified && " · Email verified"}
                      </small>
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
                      <MoreIcon />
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
                  <Arrow />
                </button>
                <button type="button" aria-label="Next page" disabled={pageNumber >= lastPage} onClick={() => setPageNumber(pageNumber + 1)}>
                  <Arrow to="right" />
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
