"use client";

import Image from "next/image";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useState, type FormEvent } from "react";

import type { Game, Region } from "@/lib/auth";
import { gameGenres } from "@/lib/site-data";

import styles from "./dashboard.module.css";

type GamesPanelProps = {
  games: Game[];
  gameLimit: number | null;
  regions: Region[];
  defaultRegion: string;
};

const errorMessages: Record<string, string> = {
  invalid_name: "Use a name of 1 to 60 characters.",
  name_taken: "You already have a game with this name.",
  game_limit: "Your plan has no room for another game.",
  unknown_region: "That region has no server anymore. Pick another one.",
  region_down: "Every server of that region is down right now. Pick another one or try again soon.",
  node_down: "The server picked for this game didn't answer. Try again.",
};

const defaultError = "Something went wrong. Try again.";
const tones = ["#ffe0d2", "#d5e9f6", "#e4dff7", "#dbf3e0", "#fbeccb", "#d6f1ee"];

// The same genre keeps the same color
function tone(genre: string) {
  return tones[gameGenres.indexOf(genre) % tones.length];
}

function createdOn(date: string) {
  return new Date(date).toLocaleDateString("en-US", { dateStyle: "medium", timeZone: "UTC" });
}

export function GamesPanel({ games, gameLimit, regions, defaultRegion }: GamesPanelProps) {
  const router = useRouter();
  const [creating, setCreating] = useState(false);
  const [name, setName] = useState("");
  const [genre, setGenre] = useState(gameGenres[0]);
  const [region, setRegion] = useState(defaultRegion);

  // Even one region is shown, a game stays where it opens so the developer sees where that is
  const pickRegion = regions.length > 0;
  const [error, setError] = useState<string | null>(null);
  const [pending, setPending] = useState(false);

  const full = gameLimit !== null && games.length >= gameLimit;

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setError(null);

    try {
      const response = await fetch("/api/games", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ name, genre, ...(pickRegion ? { region } : {}) }),
      });

      if (response.ok) {
        setName("");
        setRegion(defaultRegion);
        setCreating(false);
        router.refresh();
      } else {
        const body = (await response.json().catch(() => null)) as { error?: string } | null;

        setError((body?.error && errorMessages[body.error]) || defaultError);
      }
    } catch {
      setError("Can't reach the server. Check your connection.");
    }

    setPending(false);
  }

  return (
    <section className={styles.games}>
      <div className={styles.gamesHead}>
        <h2>Games</h2>

        {full ? (
          <Link className={styles.limit} href="/dashboard/plans">
            Upgrade to add more
          </Link>
        ) : (
          <button className="button" type="button" aria-expanded={creating} onClick={() => setCreating(!creating)}>
            {creating ? "Cancel" : "Create game"}
          </button>
        )}
      </div>

      <div className={`${styles.create} ${creating && !full ? styles.createOpen : ""}`}>
        <div>
          <form className={`${styles.form} ${pickRegion ? styles.formRegions : ""}`} onSubmit={submit}>
            <label>
              Name
              <input value={name} maxLength={60} required placeholder="My new game" onChange={(event) => setName(event.target.value)} />
            </label>

            <label>
              Genre
              <select value={genre} onChange={(event) => setGenre(event.target.value)}>
                {gameGenres.map((item) => (
                  <option key={item}>{item}</option>
                ))}
              </select>
            </label>

            {pickRegion && (
              <label title="A game stays in the region it opens in, for good">
                Region
                <select value={region} onChange={(event) => setRegion(event.target.value)}>
                  {regions.map((item) => (
                    <option key={item.name} value={item.name} disabled={item.healthy === 0}>
                      {item.healthy === 0 ? `${item.name} (down)` : item.name}
                    </option>
                  ))}
                </select>
              </label>
            )}

            <button className="button" type="submit" disabled={pending}>
              {pending ? "Creating..." : "Create"}
            </button>

            {error && (
              <p className={styles.error} role="alert">
                {error}
              </p>
            )}
          </form>
        </div>
      </div>

      {games.length === 0 ? (
        <div className={styles.empty}>
          <Image src="/characters/empty.webp" width={709} height={900} alt="" />
          <h3>No games yet</h3>
          <p>Create your first game and it will show up here.</p>
        </div>
      ) : (
        <ul className={styles.list}>
          {games.map((game) => (
            <li key={game.id}>
              <Link href={`/dashboard/games/${game.id}`}>
                <span className={styles.badge} style={{ background: tone(game.genre) }} aria-hidden="true">
                  {game.name[0].toUpperCase()}
                </span>
                <span className={styles.gameName}>
                  <b>{game.name}</b>
                  <small>
                    Created {createdOn(game.createdAt)}
                    {game.region ? ` · ${game.region}` : ""}
                  </small>
                  {game.pending && <small>Opening on a server of {game.region}…</small>}
                  {game.down && !game.pending && <small className={styles.down}>This node has a problem, we are working on it.</small>}
                </span>
                <span className={styles.genre}>{game.genre}</span>
              </Link>
            </li>
          ))}
        </ul>
      )}
    </section>
  );
}
