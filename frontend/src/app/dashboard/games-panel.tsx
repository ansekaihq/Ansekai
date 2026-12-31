"use client";

import Image from "next/image";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useRef, useState, type FormEvent, type MouseEvent } from "react";

import { JamChoice } from "@/components/jams/jam-choice";
import type { Game, Region } from "@/lib/auth";
import type { Dictionary } from "@/lib/i18n";
import type { JamPlace } from "@/lib/jams";
import { speedOf, timePing } from "@/lib/ping";
import { pictureAlt } from "@/lib/site-data";

import styles from "./dashboard.module.css";

type GamesPanelProps = {
  games: Game[];
  gameLimit: number | null; // With the places of the game jams
  places: JamPlace[]; // Of the game jams that hold no game yet
  plan: string; // The name of the plan
  regions: Region[];
  defaultRegion: string;
  closed: boolean; // No server takes new games now
  words: Pick<Dictionary["dashboard"], "regionClosed" | "newGamesClosed" | "firstGameLater">;
};

const errorMessages: Record<string, string> = {
  invalid_name: "Use a name of 1 to 60 characters.",
  name_taken: "You already have a game with this name.",
  game_limit: "Your plan has no room for another game.",
  unknown_jam: "That jam is over or you aren't in it any more. Pick another place.",
  jam_place_taken: "That jam holds a game of yours already. Pick another place.",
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

// The dialog element covers the whole screen behind its box, a click outside the box is a click on the backdrop
function closeOnBackdrop(event: MouseEvent<HTMLDialogElement>) {
  const box = event.currentTarget.getBoundingClientRect();

  if (event.target === event.currentTarget && (event.clientX < box.left || event.clientX > box.right || event.clientY < box.top || event.clientY > box.bottom)) {
    event.currentTarget.close();
  }
}

export function GamesPanel({ games, gameLimit, places, plan, regions, defaultRegion, closed, words }: GamesPanelProps) {
  const router = useRouter();
  const modal = useRef<HTMLDialogElement>(null);
  const [name, setName] = useState("");
  const [region, setRegion] = useState(defaultRegion);
  const [jam, setJam] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [pending, setPending] = useState(false);
  const [pings, setPings] = useState<Record<string, number | null>>({});

  const planFull = gameLimit !== null && games.length >= gameLimit - places.length; // What is left belongs to the jams
  const full = planFull && places.length === 0; // A free place of a jam takes a game, also of an account above its plan

  function open() {
    setName("");
    setJam(places[0]?.slug ?? null); // Who joined a jam makes a game for it first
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
        body: JSON.stringify({ name, ...(regions.length > 0 ? { region } : {}), ...(jam ? { jam } : {}) }),
      });

      if (response.ok) {
        modal.current?.close();
        router.refresh();
      } else {
        const body = (await response.json().catch(() => null)) as { error?: string } | null;

        const messages: Record<string, string> = { ...errorMessages, region_closed: words.regionClosed, new_games_closed: words.newGamesClosed };

        setError((body?.error && messages[body.error]) || defaultError);

        // The list is from before a server was switched off, the next pick is among those that are left
        if (body?.error === "region_closed" || body?.error === "new_games_closed" || body?.error === "unknown_region") {
          router.refresh();
        }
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
        ) : closed ? null : (
          <button className="button" type="button" onClick={open}>
            Create game
          </button>
        )}
      </div>

      {closed && (
        <p className={styles.closed} role="status">
          {words.newGamesClosed}
        </p>
      )}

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

          {places.length > 0 && (
            <JamChoice
              name="jam"
              label="What is it for?"
              places={places}
              none={{ text: planFull ? `${plan} is full, so this game has to be for a jam` : `A game of ${plan} like any other`, full: planFull }}
              value={jam}
              disabled={pending}
              onPick={setJam}
            />
          )}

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
                    <span className={styles.regionText}>
                      <span className={styles.regionName}>
                        <b>{item.name}</b>
                        {item.probe !== null && (
                          <em className={styles.ping} data-speed={pings[item.name] ? speedOf(pings[item.name] as number) : undefined} title="Time to a server of this region from here">
                            {item.name in pings ? (pings[item.name] === null ? "no answer" : `${pings[item.name]} ms`) : "··· ms"}
                          </em>
                        )}
                      </span>
                      <small>
                        <i className={styles.dot} aria-hidden="true" />
                        {serversOf(item)}
                      </small>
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
          <Image src="/characters/engineer.webp" width={720} height={900} alt={pictureAlt.en.engineer} />
          <h3>No games yet</h3>
          <p>{closed ? words.firstGameLater : "Create your first game and it will show up here."}</p>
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
                  <small>
                    Created {createdOn(game.createdAt)}
                    {game.jam && <span className={styles.forJam}>For {game.jam}</span>}
                  </small>
                  {game.locked && <small className={styles.down}>Stopped: over the game limit of your plan.</small>}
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
