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

// Healthy, some servers down, or every server down
function healthOf(region: Region) {
  return region.healthy === 0 ? "down" : region.healthy < region.servers ? "partial" : "healthy";
}

const shownServers = 6; // A region with more servers shows this many bars and the number
const pingRounds = 3; // The best of a few, after one that opens the connection
const closestMargin = 10; // Milliseconds

// How long a ping takes from this browser to a server of the region, the developer is often near the players
async function timePing(probe: string): Promise<number | null> {
  const address = `${probe}/api/network/ping`;

  try {
    await fetch(address, { cache: "no-store" });

    let best = Number.POSITIVE_INFINITY;

    for (let round = 0; round < pingRounds; round++) {
      const start = performance.now();
      const response = await fetch(address, { cache: "no-store" });

      if (!response.ok) {
        return null;
      }

      best = Math.min(best, performance.now() - start);
    }

    return Math.max(1, Math.round(best));
  } catch {
    return null;
  }
}

function speedOf(ping: number) {
  return ping < 80 ? "fast" : ping < 180 ? "ok" : "slow";
}

function Globe() {
  return (
    <svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" aria-hidden="true">
      <circle cx="12" cy="12" r="9" />
      <path d="M3 12h18M12 3c2.5 2.6 3.8 5.6 3.8 9s-1.3 6.4-3.8 9c-2.5-2.6-3.8-5.6-3.8-9S9.5 5.6 12 3z" />
    </svg>
  );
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
  const [pings, setPings] = useState<Record<string, number | null>>({});

  const full = gameLimit !== null && games.length >= gameLimit;
  // A region is the closest only when it is clearly faster, a few milliseconds are noise
  const measured = Object.entries(pings)
    .filter((entry): entry is [string, number] => entry[1] !== null)
    .sort((left, right) => left[1] - right[1]);
  const closest = measured.length > 1 && measured[1][1] - measured[0][1] >= closestMargin ? measured[0][0] : null;

  function open() {
    setName("");
    setRegion(regions.some((item) => item.name === defaultRegion && item.healthy > 0) ? defaultRegion : (regions.find((item) => item.healthy > 0)?.name ?? defaultRegion));
    setError(null);
    setPings({});
    modal.current?.showModal();

    // Every region at once, each card shows its number as soon as it has one
    for (const item of regions) {
      if (item.probe !== null) {
        void timePing(item.probe).then((ping) => setPings((known) => ({ ...known, [item.name]: ping })));
      }
    }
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
                    data-health={healthOf(item)}
                    onClick={() => setRegion(item.name)}
                  >
                    <span className={styles.regionIcon}>
                      <Globe />
                    </span>
                    <span className={styles.regionText}>
                      <span className={styles.regionName}>
                        <b>{item.name}</b>
                        {item.probe !== null && (
                          <em className={styles.ping} data-speed={pings[item.name] ? speedOf(pings[item.name] as number) : undefined} title="Time to a server of this region from here">
                            {item.name in pings ? (pings[item.name] === null ? "no answer" : `${pings[item.name]} ms`) : "··· ms"}
                          </em>
                        )}
                      </span>
                      {closest === item.name && <span className={styles.closest}>Closest to you</span>}
                      <small>
                        <i className={styles.dot} aria-hidden="true" />
                        {serversOf(item)}
                      </small>
                      <span className={styles.bars} aria-hidden="true">
                        {Array.from({ length: Math.min(item.servers, shownServers) }, (_, index) => (
                          <i key={index} data-up={index < item.healthy || undefined} />
                        ))}
                      </span>
                    </span>
                    <span className={styles.check} aria-hidden="true">
                      <svg viewBox="0 0 24 24" width="12" height="12" fill="none" stroke="currentColor" strokeWidth="3.2" strokeLinecap="round" strokeLinejoin="round">
                        <path d="m5 12.5 4.5 4.5L19 7.5" />
                      </svg>
                    </span>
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
