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
};

const searchDelayMs = 250;

function formatted(date: string | null) {
  return date ? new Date(date).toLocaleString("en-US", { dateStyle: "medium", timeStyle: "short" }) : "Never";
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

  return (
    <section className={styles.card}>
      <h2>Users</h2>

      <input className={styles.search} type="search" aria-label="Search by email" placeholder="Search by email" value={typed} onChange={(event) => setTyped(event.target.value)} />

      {failed && <p className={styles.error}>Couldn&apos;t load the users. Try again.</p>}

      {page && page.players.length === 0 && <p className={styles.none}>{search ? "No user matches this search." : "No users yet. Players show up here when they sign up."}</p>}

      {page && page.players.length > 0 && (
        <>
          <div className={styles.tableFrame}>
            <table className={styles.table}>
              <thead>
                <tr>
                  <th scope="col">Email</th>
                  <th scope="col">Joined</th>
                  <th scope="col">Last sign in</th>
                  <th scope="col" className={styles.number}>
                    Sessions
                  </th>
                  <th scope="col" className={styles.menuColumn}>
                    <span className={styles.hiddenText}>Actions</span>
                  </th>
                </tr>
              </thead>
              <tbody>
                {page.players.map((player) => (
                  <tr key={player.id} onContextMenu={(event) => openMenu(event, player)}>
                    <td>{player.email}</td>
                    <td>{formatted(player.createdAt)}</td>
                    <td>{formatted(player.lastSignInAt)}</td>
                    <td className={styles.number}>{player.activeSessions}</td>
                    <td className={styles.menuColumn}>
                      <button className={styles.rowMenu} type="button" aria-label={`Actions for ${player.email}`} aria-haspopup="menu" onClick={(event) => openMenu(event, player)}>
                        ⋯
                      </button>
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>

          <div className={styles.pager}>
            <span>
              {page.total} {page.total === 1 ? "user" : "users"}
            </span>

            <div>
              <button type="button" disabled={pageNumber === 1} onClick={() => setPageNumber(pageNumber - 1)}>
                Previous
              </button>
              <button type="button" disabled={pageNumber >= lastPage} onClick={() => setPageNumber(pageNumber + 1)}>
                Next
              </button>
            </div>
          </div>
        </>
      )}

      <UserActions gameId={gameId} menu={menu} onClose={() => setMenu(null)} onChanged={() => setVersion(version + 1)} />
    </section>
  );
}
