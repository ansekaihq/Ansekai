"use client";

import { useEffect, useState } from "react";

import { timeAgo, toneOf } from "@/lib/format";

import styles from "../game.module.css";

type Report = { at: string; template: string; room: string; player: string; object: number; kind: string; by: number; suspicion: number; kicked: boolean };

type Suspect = { id: string; name: string; reports: Report[]; worst: number; last: string; kicked: boolean };

const kinds: Record<string, string> = { wall: "Through a wall", inside: "Inside a wall", speed: "Too fast", teleport: "A jump", float: "Floating" };

// The players whose moves broke the rules in rooms with a world, the most suspicious first; a row opens its reports
export function CheatList({ gameId }: { gameId: string }) {
  const [suspects, setSuspects] = useState<Suspect[] | null>(null);
  const [opened, setOpened] = useState<string | null>(null);

  useEffect(() => {
    void (async () => {
      const response = await fetch(`/api/game/rooms/cheats?id=${gameId}`);

      if (!response.ok) {
        return;
      }

      const body = (await response.json()) as { reports: Report[]; players: Record<string, string | null> };
      const byPlayer = new Map<string, Suspect>();

      for (const report of body.reports) {
        const suspect = byPlayer.get(report.player) ?? {
          id: report.player,
          name: body.players[report.player] ?? `Guest ${report.player.slice(0, 8)}`,
          reports: [],
          worst: 0,
          last: report.at,
          kicked: false,
        };

        suspect.reports.push(report);
        suspect.worst = Math.max(suspect.worst, report.suspicion);
        suspect.kicked ||= report.kicked;
        suspect.last = report.at > suspect.last ? report.at : suspect.last;
        byPlayer.set(report.player, suspect);
      }

      setSuspects([...byPlayer.values()].sort((first, second) => second.worst - first.worst));
    })();
  }, [gameId]);

  if (!suspects) {
    return null;
  }

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <h2>Cheats</h2>
      </div>

      {suspects.length === 0 ? (
        <p className={styles.hint}>
          In a room whose template has a world, a move through a wall, inside one, too fast, a jump or a held ball that floats is taken back and shows up here with how suspicious its player is. Nothing yet.
        </p>
      ) : (
        <ul className={styles.roomList} aria-label="Cheats">
          {suspects.map((suspect) => (
            <li key={suspect.id} className={styles.cheatItem}>
              <button className={`${styles.roomRow} ${styles.cheatRow}`} type="button" aria-expanded={opened === suspect.id} onClick={() => setOpened(opened === suspect.id ? null : suspect.id)}>
                <span className={styles.roomMark} style={{ background: toneOf(suspect.id) }} aria-hidden="true">
                  {suspect.name[0]?.toUpperCase()}
                </span>
                <span className={styles.userMain}>
                  <b>{suspect.name}</b>
                  <small>
                    {suspect.reports.length} {suspect.reports.length === 1 ? "report" : "reports"} · last {timeAgo(suspect.last)}
                  </small>
                </span>
                <span className={styles.cheatMeter} aria-label={`Suspicion ${suspect.worst.toFixed(2)}`}>
                  <i style={{ width: `${suspect.worst * 100}%` }} />
                </span>
                <span className={styles.userSeen}>
                  {suspect.worst.toFixed(2)}
                  <small>at most</small>
                </span>
                {suspect.kicked ? <span className={`${styles.accessTag} ${styles.accessServer}`}>Kicked</span> : <span />}
              </button>

              {opened === suspect.id && (
                <ul className={styles.cheatReports} aria-label={`Reports of ${suspect.name}`}>
                  {suspect.reports.map((report, index) => (
                    <li key={index}>
                      <time dateTime={report.at}>{new Date(report.at).toLocaleString("en-US", { dateStyle: "short", timeStyle: "short" })}</time>
                      <b>{kinds[report.kind] ?? report.kind}</b>
                      <span>{report.by.toFixed(2)} m past</span>
                      <span>suspicion {report.suspicion.toFixed(2)}</span>
                      <span>
                        {report.template} · <code>{report.room.slice(0, 8)}</code>
                      </span>
                      {report.kicked && <span className={`${styles.accessTag} ${styles.accessServer}`}>Kicked</span>}
                    </li>
                  ))}
                </ul>
              )}
            </li>
          ))}
        </ul>
      )}
    </section>
  );
}
