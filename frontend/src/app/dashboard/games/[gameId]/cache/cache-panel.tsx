"use client";

import { useEffect, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { bytes } from "@/lib/format";

import styles from "../game.module.css";

type CacheUsage = { memory: number; disk: number; keys: number; accountDisk: number; memoryLimit: number; diskLimit: number };

const refreshMs = 5000;

export function CachePanel({ gameId }: { gameId: string }) {
  const [usage, setUsage] = useState<CacheUsage | null>(null);
  const [failed, setFailed] = useState(false);
  const [asking, setAsking] = useState(false);
  const [clearing, setClearing] = useState(false);

  useEffect(() => {
    const controller = new AbortController();

    const load = () => {
      fetch(`/api/game/cache?${new URLSearchParams({ id: gameId })}`, { signal: controller.signal })
        .then(async (response) => {
          if (!response.ok) {
            throw new Error(`Loading failed with ${response.status}`);
          }

          setUsage((await response.json()) as CacheUsage);
          setFailed(false);
        })
        .catch((error: Error) => {
          if (error.name !== "AbortError") {
            setFailed(true);
          }
        });
    };

    load();

    const timer = window.setInterval(load, refreshMs);

    return () => {
      window.clearInterval(timer);
      controller.abort();
    };
  }, [gameId]);

  async function clear() {
    setClearing(true);

    try {
      const response = await fetch("/api/game/cache/clear", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId }),
      });

      if (response.ok) {
        setUsage((old) => (old ? { ...old, memory: 0, disk: 0, keys: 0, accountDisk: Math.max(old.accountDisk - old.disk, 0) } : old));
      } else {
        setFailed(true);
      }
    } finally {
      setClearing(false);
      setAsking(false);
    }
  }

  if (!usage) {
    return failed ? <p className={styles.error}>Couldn&apos;t load the cache. Try again.</p> : null;
  }

  return (
    <section className={styles.card} aria-label="Cache">
      <div className={styles.cardHead}>
        <h2>Now</h2>
      </div>

      <dl className={styles.traffic}>
        <div>
          <dt>In memory</dt>
          <dd>{bytes(usage.memory)}</dd>
          <small>Your plan keeps {bytes(usage.memoryLimit)} for you</small>
        </div>
        <div>
          <dt>On disk</dt>
          <dd>{bytes(usage.disk)}</dd>
          <small>
            {bytes(usage.accountDisk)} of {bytes(usage.diskLimit)} in your account
          </small>
        </div>
        <div>
          <dt>Keys</dt>
          <dd>{usage.keys.toLocaleString("en-US")}</dd>
          <small>Of this game</small>
        </div>
      </dl>

      <p className={styles.hint}>
        Memory above what your plan keeps is lent while the server has room, and the oldest lent keys go first when it doesn&apos;t. The disk is part of your cloud saves, its oldest keys make room when Player Data needs it. The game picks the tier of every key.
      </p>

      <button type="button" className={styles.dangerButton} onClick={() => setAsking(true)} disabled={clearing || usage.keys === 0}>
        Empty the cache
      </button>

      {asking && (
        <ConfirmDialog
          title="Empty the cache?"
          subject={`${usage.keys.toLocaleString("en-US")} ${usage.keys === 1 ? "key" : "keys"}, ${bytes(usage.memory + usage.disk)}`}
          text="Every key of this game in memory and on disk goes now. The game fills it again as it runs."
          action="Empty it"
          pending={clearing}
          onClose={() => setAsking(false)}
          onConfirm={() => void clear()}
        />
      )}
    </section>
  );
}
