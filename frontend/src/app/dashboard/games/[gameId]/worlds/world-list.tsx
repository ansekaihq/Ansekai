"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useEffect, useRef, useState, type FormEvent } from "react";

import { timeAgo, toneOf } from "@/lib/format";

import styles from "../game.module.css";

export type World = {
  id: string;
  name: string;
  engine: "panel" | "unity" | "godot";
  locked: boolean;
  version: number;
  updatedAt: string;
  size: number | null;
  bodies: number | null;
  triangles: number | null;
};

type Limits = { worlds: number; bytes: number; fileSize: number };

export const engineLabels: Record<World["engine"], string> = { panel: "Panel", unity: "Unity", godot: "Godot" };

const problems: Record<string, string> = {
  name_taken: "A world has this name already.",
  invalid_name: "Names use letters, digits, spaces and - _ . only.",
  too_many_worlds: "A game can have 20 worlds.",
};

export function bytes(count: number) {
  const megabytes = count / 1024 / 1024;

  return count >= 1024 * 1024 ? `${Number.isInteger(megabytes) ? megabytes : megabytes.toFixed(1)} MB` : `${Math.max(1, Math.round(count / 1024))} KB`;
}

export function WorldList({ gameId }: { gameId: string }) {
  const router = useRouter();
  const creating = useRef<HTMLDialogElement>(null);
  const [worlds, setWorlds] = useState<World[] | null>(null);
  const [used, setUsed] = useState(0);
  const [limits, setLimits] = useState<Limits | null>(null);
  const [name, setName] = useState("");
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);

  useEffect(() => {
    void (async () => {
      const response = await fetch(`/api/game/worlds?id=${gameId}`);

      if (response.ok) {
        const body = await response.json();

        setWorlds(body.worlds);
        setUsed(body.bytes);
        setLimits(body.limits);
      }
    })();
  }, [gameId]);

  async function create(event: FormEvent) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    const response = await fetch("/api/game/worlds/create", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ gameId, name: name.trim() }),
    });
    const body = await response.json().catch(() => ({}));

    setPending(false);

    if (!response.ok) {
      setProblem(problems[body.error] ?? "The world couldn't be made.");
      return;
    }

    router.push(`/dashboard/games/${gameId}/worlds/${body.world.id}`);
  }

  return (
    <>
      {limits && (
        <p className={styles.hint}>
          {worlds?.length ?? 0} of {limits.worlds} worlds, {bytes(used)} of {bytes(limits.bytes)} kept. An export from Unity or Godot is locked here, the next export is its next version.
        </p>
      )}

      {worlds && worlds.length === 0 && (
        <section className={styles.card}>
          <div className={styles.cardHead}>
            <h2>No world yet</h2>
            <button className={styles.quietButton} type="button" onClick={() => creating.current?.showModal()}>
              + New world
            </button>
          </div>
          <p className={styles.hint}>
            Export a scene with Ansekai → Export scene in Unity or Godot: every still collider goes in, a deploy key that writes is enough. Or make one here and place its shapes yourself.
          </p>
        </section>
      )}

      {worlds && worlds.length > 0 && (
        <ul className={styles.pluginGrid} aria-label="Worlds">
          {worlds.map((world) => (
            <li key={world.id}>
              <div className={styles.pluginCard}>
                <Link className={styles.pluginTop} href={`/dashboard/games/${gameId}/worlds/${world.id}`} data-iris="off">
                  <span className={styles.pluginMark} style={{ background: toneOf(world.name) }} aria-hidden="true">
                    {world.name[0]?.toUpperCase()}
                  </span>
                  <b>{world.name}</b>
                  <span className={`${styles.loopState} ${world.version > 0 ? styles.loopOn : ""}`}>
                    <i aria-hidden="true" />
                    {world.version === 0 ? "Empty" : `v${world.version}`}
                  </span>
                </Link>

                <dl className={styles.loopStats}>
                  <div>
                    <dt>Bodies</dt>
                    <dd>{world.bodies ?? 0}</dd>
                  </div>
                  <div>
                    <dt>Triangles</dt>
                    <dd>{(world.triangles ?? 0).toLocaleString()}</dd>
                  </div>
                  <div>
                    <dt>Size</dt>
                    <dd>{world.size === null ? "–" : bytes(world.size)}</dd>
                  </div>
                </dl>

                <div className={styles.loopFoot}>
                  <small>
                    {world.locked ? `From ${engineLabels[world.engine]} · locked` : "Made here"} · {timeAgo(world.updatedAt)}
                  </small>

                  <Link className={styles.quietButton} href={`/dashboard/games/${gameId}/worlds/${world.id}`} data-iris="off">
                    View
                  </Link>
                </div>
              </div>
            </li>
          ))}

          <li>
            <button className={`${styles.pluginCard} ${styles.pluginNew}`} type="button" onClick={() => creating.current?.showModal()}>
              + New world
            </button>
          </li>
        </ul>
      )}

      <dialog ref={creating} className={styles.smallModal} onClose={() => setProblem(null)}>
        <form onSubmit={create}>
          <h2>New world</h2>
          <p className={styles.hint}>A world made here is edited here. One from Unity or Godot comes with its export.</p>
          <input className={styles.roomField} value={name} onChange={(event) => setName(event.target.value)} placeholder="Training ground" maxLength={64} autoFocus />
          {problem && <p className={styles.error}>{problem}</p>}
          <div className={styles.modalActions}>
            <button className={styles.quietButton} type="button" onClick={() => creating.current?.close()}>
              Cancel
            </button>
            <button className="button" type="submit" disabled={pending || !name.trim()}>
              Make it
            </button>
          </div>
        </form>
      </dialog>
    </>
  );
}
