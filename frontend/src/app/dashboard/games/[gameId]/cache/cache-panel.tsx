"use client";

import { useEffect, useState, type CSSProperties } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { bytes } from "@/lib/format";

import styles from "../game.module.css";

type CacheUsage = {
  memory: number;
  disk: number;
  keys: number;
  accountDisk: number;
  memoryLimit: number;
  diskLimit: number; // What the plan allows the cache on disk of the whole account
  gameDiskLimit: number; // What this game allows itself, the plan when it set nothing
  ownDiskLimit: boolean;
};

const refreshMs = 5000;
const megabyte = 1000 * 1000;

export function CachePanel({ gameId }: { gameId: string }) {
  const [usage, setUsage] = useState<CacheUsage | null>(null);
  const [failed, setFailed] = useState(false);
  const [asking, setAsking] = useState(false);
  const [clearing, setClearing] = useState(false);
  const [limit, setLimit] = useState<number | null>(null); // Megabytes while the slider moves, null follows the server
  const [saving, setSaving] = useState(false);
  const [saved, setSaved] = useState<"saved" | "failed" | null>(null);
  const [version, setVersion] = useState(0);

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
  }, [gameId, version]);

  // A smaller limit drops the oldest keys of this game on disk at once, null gives it the whole plan again
  async function saveLimit(maxDisk: number | null) {
    setSaving(true);
    setSaved(null);

    try {
      const response = await fetch("/api/game/cache/settings", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, maxDisk }),
      });

      setSaved(response.ok ? "saved" : "failed");

      if (response.ok) {
        setLimit(null);
        setVersion((known) => known + 1);
      }
    } catch {
      setSaved("failed");
    }

    setSaving(false);
  }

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

  const planMegabytes = Math.floor(usage.diskLimit / megabyte);
  const chosen = limit ?? Math.round(usage.gameDiskLimit / megabyte);
  const dropping = chosen * megabyte < usage.disk;

  return (
    <>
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

      <section className={styles.card} aria-label="Disk of this game">
        <div className={styles.cardHead}>
          <h2>Disk of this game</h2>
          <span className={styles.meterMonth}>{bytes(chosen * megabyte)} of {bytes(usage.diskLimit)}</span>
        </div>

        <div className={styles.diskLimit}>
          <input
            type="range"
            min={0}
            max={planMegabytes}
            step={1}
            value={chosen}
            aria-label="Most this game keeps on disk, in megabytes"
            style={{ "--fill": `${planMegabytes > 0 ? (chosen / planMegabytes) * 100 : 0}%`, "--used": `${Math.min((usage.disk / usage.diskLimit) * 100, 100)}%` } as CSSProperties}
            onChange={(event) => {
              setLimit(Number(event.target.value));
              setSaved(null);
            }}
          />
          <label className={styles.diskInput}>
            <input
              type="number"
              min={0}
              max={planMegabytes}
              value={chosen}
              onChange={(event) => {
                setLimit(Math.max(0, Math.min(planMegabytes, Math.round(Number(event.target.value) || 0))));
                setSaved(null);
              }}
            />
            MB
          </label>
        </div>

        <p className={styles.hint}>
          {dropping
            ? `This game keeps ${bytes(usage.disk)} on disk now, saving drops its oldest keys until it fits.`
            : "Your plan allows the cache of the whole account this much on disk, this game can keep to less of it. When it is full, its oldest keys on disk go first."}
        </p>

        <div className={styles.saveRow}>
          <button className="button" type="button" disabled={saving || limit === null} onClick={() => void saveLimit(chosen * megabyte)}>
            {saving ? "Saving..." : "Save the limit"}
          </button>
          {usage.ownDiskLimit && (
            <button className={styles.quietButton} type="button" disabled={saving} onClick={() => void saveLimit(null)}>
              Use the whole plan
            </button>
          )}
          <span role="status">{saved === "saved" ? "Saved." : saved === "failed" ? "Couldn't save that. Try again." : ""}</span>
        </div>
      </section>
    </>
  );
}
