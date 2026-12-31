"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import { bytes } from "@/lib/format";

import styles from "./game.module.css";

type Usage = {
  storage: { playerData: number; realtime: number; content?: number; files: number; cache: number; accountUsed: number; accountLimit: number; plan: string };
  live: {
    loops: number;
    loopMemory: number;
    cacheMemory: number;
    cacheMemoryLimit: number;
    ticksPerSecond: number;
    cpuPercent: number; // Everything of the game, 100 is one core
    budgetPercent: number; // Only loops, of what the plan gives them
  };
  bill: {
    planDollars: number;
    gameDollars: number; // This game so far
    spentDollars: number; // Every game of the account so far, without the plan
    estimatedDollars: number; // The use of every game at the end of the month, without the plan
    estimate: { traffic: number; plugins: number; loops: number; downloads: number; mails?: number }; // A server of 1.24 knows no mails
    monthEnd: string;
  };
  prices: { cpuSecond: number; megabyteMinute: number; millionTicks: number; millionRuns: number };
  realtime: { month: string; readBytes: number; writeBytes: number; totalDollars: number };
  plugins: { runs: number; includedRuns: number; dollars: number; runDollars: number; cpuDollars: number; memoryDollars: number };
  loops: { ticks: number; dollars: number; memoryDollars: number; cpuDollars: number; tickDollars: number };
};

const refreshMs = 2000;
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

function dayName(day: string) {
  return new Date(`${day}T00:00:00Z`).toLocaleDateString("en-US", { month: "long", day: "numeric", timeZone: "UTC" });
}

function count(value: number) {
  return value.toLocaleString("en-US");
}

// The home of a game: what runs now, what is kept and what it costs
// Plan is the name of the plan of the account
export function UsagePanel({ gameId, plan }: { gameId: string; plan: string }) {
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

  const { storage, live, bill, prices, realtime, plugins, loops } = usage;
  const content = storage.content ?? 0;
  const game = storage.playerData + storage.realtime + content + storage.files + storage.cache;
  const others = Math.max(storage.accountUsed - game, 0);
  const full = (storage.accountUsed / storage.accountLimit) * 100;
  const left = Math.max(storage.accountLimit - storage.accountUsed, 0);
  const over = Math.max(storage.accountUsed - storage.accountLimit, 0);

  // A server that lifted every limit has no bill and no wall, the meter only shows what is kept
  const unlimited = storage.plan === "unlimited";
  const scale = unlimited ? Math.max(storage.accountUsed, 1) : storage.accountLimit;
  const memory = live.loopMemory + live.cacheMemory;
  const budget = Math.min(live.budgetPercent, 100);

  const parts = [
    { label: "Player Data", value: storage.playerData, mark: styles.markData },
    { label: "Realtime Database", value: storage.realtime, mark: styles.markRealtime },
    { label: "Content", value: content, mark: styles.markContent },
    { label: "Files", value: storage.files, mark: styles.markFiles },
    { label: "Cache on disk", value: storage.cache, mark: styles.markCache },
    { label: "Other games", value: others, mark: styles.markOther },
  ];

  // What the estimate is made of
  const costs = [
    { label: "Realtime traffic", value: bill.estimate.traffic },
    { label: "Plugins", value: bill.estimate.plugins },
    { label: "Loops", value: bill.estimate.loops },
    { label: "File downloads", value: bill.estimate.downloads },
    { label: "Mails", value: bill.estimate.mails ?? 0 },
  ];

  return (
    <>
      <dl className={styles.stats} aria-label="Now">
        <div>
          <dd>{percent(live.cpuPercent)}</dd>
          <dt>CPU now</dt>
          <small className={styles.statNote} title="Requests, plugins, loops, physics and files of this game together, 100% is one core">
            {live.loops > 0 ? `Loops use ${percent(budget)} of their budget` : "Every request, plugin and loop"}
          </small>
          <span className={styles.liveBar} aria-hidden="true">
            <i style={{ width: `${budget}%` }} />
          </span>
        </div>
        <div>
          <dd>{bytes(memory)}</dd>
          <dt>Memory now</dt>
          <small className={styles.statNote} title={`Loops ${bytes(live.loopMemory)}, cache ${bytes(live.cacheMemory)} of ${bytes(live.cacheMemoryLimit)}`}>
            Loops {bytes(live.loopMemory)}, cache {bytes(live.cacheMemory)}
          </small>
        </div>
        <div>
          <dd>{count(live.ticksPerSecond)}/s</dd>
          <dt>Tick rate now</dt>
          <small className={styles.statNote} title={`${count(loops.ticks)} ticks this month`}>
            {live.loops === 1 ? "1 loop" : `${count(live.loops)} loops`} running
          </small>
        </div>
      </dl>

      {!unlimited && (
        <section className={styles.card} aria-label="Bill">
          <div className={styles.cardHead}>
            <h2>Bill</h2>
            <span className={styles.meterMonth}>{monthName(realtime.month)}</span>
          </div>

          <dl className={styles.traffic}>
            <div>
              <dt>Current plan</dt>
              <dd>{plan || storage.plan}</dd>
              <small className={styles.oneLine}>{dollars(bill.planDollars)} a month</small>
            </div>
            <div>
              <dt>Spent so far</dt>
              <dd>{dollars(bill.spentDollars)}</dd>
              <small className={styles.oneLine}>Use of every game</small>
            </div>
            <div>
              <dt>Estimated</dt>
              <dd>{dollars(bill.estimatedDollars)}</dd>
              <small className={styles.oneLine}>Use by {dayName(bill.monthEnd)}</small>
            </div>
          </dl>

          <ul className={styles.meterParts}>
            {costs.map((cost) => (
              <li key={cost.label}>
                {cost.label}
                <b>{dollars(cost.value)}</b>
              </li>
            ))}
          </ul>

          <p className={styles.hint}>
            The estimate is the use of the whole account without the plan: every game on every server, as if this month goes on the same way. Loops running now count as if they run until the end. Loops pay for memory, CPU and ticks, plugins for memory, CPU and runs above the plan: ${prices.megabyteMinute} for a MB held a minute, ${prices.cpuSecond} for a second of CPU, ${prices.millionTicks.toFixed(2)} for a million ticks and ${prices.millionRuns.toFixed(2)} for a million runs. This game used {dollars(bill.gameDollars)} so far, its plugins {dollars(plugins.dollars)} and its loops {dollars(loops.dollars)}. Billing isn&apos;t connected yet.
          </p>
        </section>
      )}

      <section className={styles.card} aria-label="Cloud saves">
        <div className={styles.cardHead}>
          <h2>Cloud saves</h2>

          {!unlimited && full >= warnAt && (
            <span className={`${styles.meterState} ${full >= 100 ? styles.meterFull : ""}`} role="status">
              <span aria-hidden="true">!</span>
              {full >= 100 ? "Full, new saves are refused" : "Almost full"}
            </span>
          )}
        </div>

        <p className={styles.meterTotal}>
          <span>
            <b>{bytes(storage.accountUsed)}</b> {unlimited ? "used" : `of ${bytes(storage.accountLimit)} used`}
          </span>
          <b className={styles.meterPercent}>{unlimited ? "No limit" : `${percent(full)} full`}</b>
        </p>

        {!unlimited && over > 0 && (
          <p className={styles.overPlan} role="status">
            One plan counts for all your games on all servers together, and they keep {bytes(over)} more than the {plan} plan gives. Nothing of yours is deleted and everything can be read, but nothing that takes more space is saved. Delete what your games no longer need, or{" "}
            <Link href="/dashboard/plans">take a larger plan</Link>.
          </p>
        )}

        <div className={styles.meter} role="img" aria-label={`${bytes(storage.accountUsed)} of ${bytes(storage.accountLimit)} used, ${percent(full)} full`}>
          {parts.map(
            (part) =>
              part.value > 0 && (
                <i key={part.label} className={part.mark} style={{ width: `${Math.min((part.value / scale) * 100, 100)}%` }} title={`${part.label}: ${bytes(part.value)}`} />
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

          {!unlimited && (
            <li>
              <i className={styles.markLeft} aria-hidden="true" />
              Left
              <b>{bytes(left)}</b>
            </li>
          )}
        </ul>

        <p className={styles.hint}>
          {unlimited ? "This server lifted every limit, this is everything your games keep." : `Everything your games keep shares what the ${plan} plan gives, the oldest cache on disk makes room when saves need it.`}
        </p>
      </section>
    </>
  );
}
