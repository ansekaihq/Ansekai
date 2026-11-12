"use client";

import { useEffect, useState } from "react";

import { bytes } from "@/lib/format";

import styles from "./game.module.css";

type Usage = {
  storage: { playerData: number; realtime: number; cache: number; accountUsed: number; accountLimit: number; plan: string };
  realtime: {
    month: string;
    readBytes: number;
    writeBytes: number;
    readDollars: number;
    writeDollars: number;
    totalDollars: number;
    readDollarsPerGb: number;
    writeDollarsPerGb: number;
  };
  plugins: { runs: number; errors: number; micros: number; includedRuns: number; paidRuns: number; dollars: number; dollarsPerMillion: number };
  loops: { ticks: number; errors: number; micros: number; megabyteMinutes: number; dollars: number; dollarsPerMegabyteMinute: number };
  files: { gameBytes: number; accountBytes: number; accountLimit: number; maxFileSize: number; downloadBytes: number; uploadBytes: number; dollars: number; dollarsPerGb: number };
};

const refreshMs = 15000;
const warnAt = 80;

function dollars(value: number) {
  if (value === 0) {
    return "$0.00";
  }

  return value < 0.01 ? "< $0.01" : `$${value.toFixed(2)}`;
}

function percent(value: number) {
  if (value > 0 && value < 0.1) {
    return "< 0.1%";
  }

  // Down, a plan that still has room must not read as 100%
  return `${value < 10 ? value.toFixed(1) : Math.floor(value)}%`;
}

function monthName(month: string) {
  return new Date(`${month}-01T00:00:00Z`).toLocaleDateString("en-US", { month: "long", year: "numeric", timeZone: "UTC" });
}

export function UsagePanel({ gameId }: { gameId: string }) {
  const [usage, setUsage] = useState<Usage | null>(null);
  const [failed, setFailed] = useState(false);

  useEffect(() => {
    const controller = new AbortController();

    const load = () => {
      fetch(`/api/game/usage?${new URLSearchParams({ id: gameId })}`, { signal: controller.signal })
        .then(async (response) => {
          if (!response.ok) {
            throw new Error(`Loading failed with ${response.status}`);
          }

          setUsage((await response.json()) as Usage);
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

  if (!usage) {
    return failed ? <p className={styles.error}>Couldn&apos;t load the usage. Try again.</p> : null;
  }

  const { storage, realtime, plugins, loops, files } = usage;
  const averageTick = loops.ticks > 0 ? loops.micros / loops.ticks / 1000 : 0;
  const average = plugins.runs > 0 ? plugins.micros / plugins.runs / 1000 : 0;
  const game = storage.playerData + storage.realtime + storage.cache;
  const others = Math.max(storage.accountUsed - game, 0);
  const full = (storage.accountUsed / storage.accountLimit) * 100;
  const left = Math.max(storage.accountLimit - storage.accountUsed, 0);

  const plan = `${storage.plan[0]?.toUpperCase()}${storage.plan.slice(1)}`;

  const parts = [
    { label: "Player Data", value: storage.playerData, mark: styles.markData },
    { label: "Realtime Database", value: storage.realtime, mark: styles.markRealtime },
    { label: "Cache on disk", value: storage.cache, mark: styles.markCache },
    { label: "Other games", value: others, mark: styles.markOther },
  ];

  return (
    <>
      <section className={styles.card} aria-label="Cloud saves">
        <div className={styles.cardHead}>
          <h2>Cloud saves</h2>

          {full >= warnAt && (
            <span className={`${styles.meterState} ${full >= 100 ? styles.meterFull : ""}`} role="status">
              <span aria-hidden="true">!</span>
              {full >= 100 ? "Full, new saves are refused" : "Almost full"}
            </span>
          )}
        </div>

        <p className={styles.meterTotal}>
          <span>
            <b>{bytes(storage.accountUsed)}</b> of {bytes(storage.accountLimit)} used
          </span>
          <b className={styles.meterPercent}>{percent(full)} full</b>
        </p>

        <div className={styles.meter} role="img" aria-label={`${bytes(storage.accountUsed)} of ${bytes(storage.accountLimit)} used, ${percent(full)} full`}>
          {parts.map(
            (part) =>
              part.value > 0 && (
                <i key={part.label} className={part.mark} style={{ width: `${Math.min((part.value / storage.accountLimit) * 100, 100)}%` }} title={`${part.label}: ${bytes(part.value)}`} />
              ),
          )}
        </div>

        <ul className={styles.meterParts}>
          {parts.map((part) => (
            <li key={part.label}>
              <i className={part.mark} aria-hidden="true" />
              {part.label}
              <b>{bytes(part.value)}</b>
            </li>
          ))}

          <li>
            <i className={styles.markLeft} aria-hidden="true" />
            Left
            <b>{bytes(left)}</b>
          </li>
        </ul>

        <p className={styles.hint}>All games of your account share what the {plan} plan gives, this game takes {bytes(game)} of it.</p>
      </section>

      <section className={styles.card} aria-label="Files">
        <div className={styles.cardHead}>
          <h2>Files</h2>
          <span className={styles.meterMonth}>{monthName(realtime.month)}</span>
        </div>

        <dl className={styles.traffic}>
          <div>
            <dt>Kept</dt>
            <dd>{bytes(files.gameBytes)}</dd>
            <small>
              {bytes(files.accountBytes)} of {bytes(files.accountLimit)} in your account
            </small>
          </div>
          <div>
            <dt>Downloaded</dt>
            <dd>{bytes(files.downloadBytes)}</dd>
            <small>{dollars(files.dollars)}</small>
          </div>
          <div>
            <dt>Uploaded</dt>
            <dd>{bytes(files.uploadBytes)}</dd>
            <small>Free</small>
          </div>
        </dl>

        <p className={styles.hint}>
          Keeping files is inside the plan, a file can be {bytes(files.maxFileSize)} at most. ${files.dollarsPerGb.toFixed(2)} for each GB that game clients download, uploads and the panel are free. Billing isn&apos;t connected yet, so nothing is charged.
        </p>
      </section>

      <section className={styles.card} aria-label="Realtime traffic">
        <div className={styles.cardHead}>
          <h2>Realtime traffic</h2>
          <span className={styles.meterMonth}>{monthName(realtime.month)}</span>
        </div>

        <dl className={styles.traffic}>
          <div>
            <dt>Read</dt>
            <dd>{bytes(realtime.readBytes)}</dd>
            <small>{dollars(realtime.readDollars)}</small>
          </div>
          <div>
            <dt>Written</dt>
            <dd>{bytes(realtime.writeBytes)}</dd>
            <small>{dollars(realtime.writeDollars)}</small>
          </div>
          <div>
            <dt>This month</dt>
            <dd>{dollars(realtime.totalDollars)}</dd>
            <small>Estimated</small>
          </div>
        </dl>

        <p className={styles.hint}>
          ${realtime.readDollarsPerGb.toFixed(2)} for each GB read and ${realtime.writeDollarsPerGb.toFixed(2)} for each GB written. Billing isn&apos;t connected yet, so nothing is charged.
        </p>
      </section>

      <section className={styles.card} aria-label="Plugin runs">
        <div className={styles.cardHead}>
          <h2>Plugin runs</h2>
          <span className={styles.meterMonth}>{monthName(realtime.month)}</span>
        </div>

        <dl className={styles.traffic}>
          <div>
            <dt>Runs</dt>
            <dd>{plugins.runs.toLocaleString("en-US")}</dd>
            <small>{plugins.includedRuns.toLocaleString("en-US")} included</small>
          </div>
          <div>
            <dt>Above the plan</dt>
            <dd>{plugins.paidRuns.toLocaleString("en-US")}</dd>
            <small>{dollars(plugins.dollars)}</small>
          </div>
          <div>
            <dt>Average time</dt>
            <dd>{average.toFixed(2)} ms</dd>
            <small>{plugins.errors.toLocaleString("en-US")} errors</small>
          </div>
        </dl>

        <p className={styles.hint}>${plugins.dollarsPerMillion.toFixed(2)} for each million runs above the plan, code time is free. Going over never stops your game. Billing isn&apos;t connected yet, so nothing is charged.</p>
      </section>

      <section className={styles.card} aria-label="Loop memory">
        <div className={styles.cardHead}>
          <h2>Loop memory</h2>
          <span className={styles.meterMonth}>{monthName(realtime.month)}</span>
        </div>

        <dl className={styles.traffic}>
          <div>
            <dt>Memory over time</dt>
            <dd>{loops.megabyteMinutes.toLocaleString("en-US", { maximumFractionDigits: 2 })} MB min</dd>
            <small>{dollars(loops.dollars)}</small>
          </div>
          <div>
            <dt>Ticks</dt>
            <dd>{loops.ticks.toLocaleString("en-US")}</dd>
            <small>{loops.errors.toLocaleString("en-US")} errors</small>
          </div>
          <div>
            <dt>Average time</dt>
            <dd>{averageTick.toFixed(2)} ms</dd>
            <small>Free</small>
          </div>
        </dl>

        <p className={styles.hint}>${loops.dollarsPerMegabyteMinute} for each MB that a running loop holds in a minute, even when it does nothing. Ticks are free. Billing isn&apos;t connected yet, so nothing is charged.</p>
      </section>
    </>
  );
}
