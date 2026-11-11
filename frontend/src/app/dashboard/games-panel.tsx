"use client";

import Image from "next/image";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useRef, useState, type FormEvent, type MouseEvent } from "react";

import type { Game, Region } from "@/lib/auth";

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

// The same name keeps the same color
function tone(name: string) {
  let sum = 0;

  for (const letter of name) {
    sum = (sum * 31 + letter.charCodeAt(0)) % 9973;
  }

  return tones[sum % tones.length];
}

function createdOn(date: string) {
  return new Date(date).toLocaleDateString("en-US", { dateStyle: "medium", timeZone: "UTC" });
}

function serversOf(region: Region) {
  if (region.healthy === 0) {
    return "Down right now";
  }

  return `${region.servers} ${region.servers === 1 ? "server" : "servers"}${region.healthy < region.servers ? `, ${region.healthy} healthy` : ""}`;
}

// The dialog element covers the whole screen behind its box, a click outside the box is a click on the backdrop
function closeOnBackdrop(event: MouseEvent<HTMLDialogElement>) {
  const box = event.currentTarget.getBoundingClientRect();

  if (event.target === event.currentTarget && (event.clientX < box.left || event.clientX > box.right || event.clientY < box.top || event.clientY > box.bottom)) {
    event.currentTarget.close();
  }
}

export function GamesPanel({ games, gameLimit, regions, defaultRegion }: GamesPanelProps) {
  const router = useRouter();
  const modal = useRef<HTMLDialogElement>(null);
  const [name, setName] = useState("");
  const [region, setRegion] = useState(defaultRegion);
  const [error, setError] = useState<string | null>(null);
  const [pending, setPending] = useState(false);

  const full = gameLimit !== null && games.length >= gameLimit;

  function open() {
    setName("");
    setRegion(regions.some((item) => item.name === defaultRegion && item.healthy > 0) ? defaultRegion : (regions.find((item) => item.healthy > 0)?.name ?? defaultRegion));
    setError(null);
    modal.current?.showModal();
  }

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setError(null);

    try {
      const response = await fetch("/api/games", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ name, ...(regions.length > 0 ? { region } : {}) }),
      });

      if (response.ok) {
        modal.current?.close();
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
          <button className="button" type="button" onClick={open}>
            Create game
          </button>
        )}
      </div>

      <dialog ref={modal} className={styles.createModal} aria-labelledby="create-title" onClick={closeOnBackdrop}>
        <form className={styles.createForm} onSubmit={submit}>
          <div className={styles.createHead}>
            <h3 id="create-title">Create a game</h3>
            <button className={styles.close} type="button" aria-label="Close" onClick={() => modal.current?.close()}>
              ×
            </button>
          </div>

          <label className={styles.field}>
            <span>Name</span>
            <input value={name} maxLength={60} required autoFocus placeholder="My new game" onChange={(event) => setName(event.target.value)} />
          </label>

          {regions.length > 0 && (
            <fieldset className={styles.regions}>
              <legend>Region</legend>
              <p>The game opens on a server of this region and stays there for good, pick the one closest to your players.</p>

              <div role="radiogroup" aria-label="Region">
                {regions.map((item) => (
                  <button
                    key={item.name}
                    type="button"
                    role="radio"
                    aria-checked={region === item.name}
                    disabled={item.healthy === 0}
                    onClick={() => setRegion(item.name)}
                  >
                    <b>{item.name}</b>
                    <small data-down={item.healthy === 0 || undefined}>{serversOf(item)}</small>
                  </button>
                ))}
              </div>
            </fieldset>
          )}

          {error && (
            <p className={styles.error} role="alert">
              {error}
            </p>
          )}

          <div className={styles.createActions}>
            <button className={styles.cancel} type="button" onClick={() => modal.current?.close()}>
              Cancel
            </button>
            <button className="button" type="submit" disabled={pending}>
              {pending ? "Creating..." : "Create"}
            </button>
          </div>
        </form>
      </dialog>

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
                <span className={styles.badge} style={{ background: tone(game.name) }} aria-hidden="true">
                  {game.name[0].toUpperCase()}
                </span>
                <span className={styles.gameName}>
                  <b>{game.name}</b>
                  <small>Created {createdOn(game.createdAt)}</small>
                  {game.pending && <small>Opening on a server of {game.region}…</small>}
                  {game.down && !game.pending && <small className={styles.down}>This node has a problem, we are working on it.</small>}
                </span>
                {game.region && <span className={styles.region}>{game.region}</span>}
              </Link>
            </li>
          ))}
        </ul>
      )}
    </section>
  );
}
