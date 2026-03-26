"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useCallback, useEffect, useRef, useState, type FormEvent } from "react";

import { toneOf } from "@/lib/format";
import { loopStarter } from "@/lib/starter-code";

import styles from "../game.module.css";
import { LoopState, megabytes, monthlyCost, type LoopPlan, type LoopSummary } from "./loop-state";

type Log = { loop: string; failed: boolean; message: string; at: string };

const refreshMs = 2000;

const problems: Record<string, string> = {
  name_taken: "A loop has this name already.",
  invalid_name: "Names use letters, digits and _ - . : only.",
  invalid_tick_rate: "Your plan doesn't allow this tick rate.",
  too_many_loops: "A game can have 50 loops.",
  too_many_running: "Your plan can't run more loops at once.",
  not_published: "Publish this loop first.",
  tick_rate_over_plan: "Your plan doesn't allow this tick rate.",
};

export function LoopList({ gameId }: { gameId: string }) {
  const router = useRouter();
  const modal = useRef<HTMLDialogElement>(null);
  const [loops, setLoops] = useState<LoopSummary[] | null>(null);
  const [logs, setLogs] = useState<Log[]>([]);
  const [plan, setPlan] = useState<LoopPlan | null>(null);
  const [price, setPrice] = useState(0);
  const [onlyErrors, setOnlyErrors] = useState(false);
  const [failed, setFailed] = useState(false);
  const [name, setName] = useState("");
  const [rate, setRate] = useState(1);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [message, setMessage] = useState<string | null>(null);

  const shownLogs = onlyErrors ? logs.filter((line) => line.failed) : logs;

  const load = useCallback(
    async (signal?: AbortSignal) => {
      const response = await fetch(`/api/game/loops?${new URLSearchParams({ id: gameId })}`, { signal });

      if (!response.ok) {
        throw new Error(`Loading failed with ${response.status}`);
      }

      const body = (await response.json()) as { loops: LoopSummary[]; logs: Log[]; plan: LoopPlan; dollarsPerMegabyteMinute: number };

      setLoops(body.loops);
      setLogs(body.logs);
      setPlan(body.plan);
      setPrice(body.dollarsPerMegabyteMinute);
      setFailed(false);
    },
    [gameId],
  );

  useEffect(() => {
    const controller = new AbortController();

    const read = () => {
      load(controller.signal).catch((error: Error) => {
        if (error.name !== "AbortError") {
          setFailed(true);
        }
      });
    };

    const first = window.setTimeout(read, 0);
    const timer = window.setInterval(read, refreshMs);

    return () => {
      window.clearTimeout(first);
      window.clearInterval(timer);
      controller.abort();
    };
  }, [load]);

  async function switchLoop(loop: LoopSummary) {
    setMessage(null);

    const response = await fetch(`/api/game/loops/${loop.running ? "stop" : "start"}`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ gameId, loopId: loop.id }),
    });

    if (!response.ok) {
      const body = (await response.json().catch(() => null)) as { error?: string } | null;

      setMessage(problems[body?.error ?? ""] ?? "Couldn't do that. Try again.");
    }

    await load().catch(() => setFailed(true));
  }

  async function create(event: FormEvent) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch("/api/game/loops/create", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, name: name.trim(), tickRate: rate, source: loopStarter }),
      });

      const body = (await response.json().catch(() => null)) as { id?: string; error?: string } | null;

      if (response.ok && body?.id) {
        // The page stays alive behind the next one, an open modal would keep blocking it
        modal.current?.close();
        setName("");
        setPending(false);
        router.push(`/dashboard/games/${gameId}/loops/${body.id}`);
        return;
      }

      setProblem(problems[body?.error ?? ""] ?? "Couldn't do that. Try again.");
    } catch {
      setProblem("Couldn't do that. Try again.");
    }

    setPending(false);
  }

  return (
    <>
      {plan && (
        <p className={styles.hint}>
          Your plan runs {plan.maxLoops} {plan.maxLoops === 1 ? "loop" : "loops"} at once, up to {plan.maxTickRate} ticks a second. Together they get {plan.budgetMs} ms of code time in every second, ticks above that wait. A loop is paid by the memory it holds while it runs, ${price} for each MB in a minute, even when it does nothing.
        </p>
      )}

      {failed && <p className={styles.error}>Couldn&apos;t load the loops. Try again.</p>}
      {message && <p className={styles.error}>{message}</p>}

      {loops?.length === 0 && (
        <section className={styles.card}>
          <div className={styles.cardHead}>
            <h2>No loops yet</h2>
            <button className={styles.addRule} type="button" onClick={() => modal.current?.showModal()}>
              + New loop
            </button>
          </div>
          <p className={styles.hint}>A loop has a tick function and runs it at its tick rate until you stop it.</p>
        </section>
      )}

      {loops && loops.length > 0 && (
        <ul className={styles.pluginGrid} aria-label="Loops">
          {loops.map((loop) => (
            <li key={loop.id}>
              <div className={styles.pluginCard}>
                <Link className={styles.pluginTop} href={`/dashboard/games/${gameId}/loops/${loop.id}`} data-iris="off">
                  <span className={styles.pluginMark} style={{ background: toneOf(loop.name) }} aria-hidden="true">
                    {loop.name[0]?.toUpperCase()}
                  </span>
                  <b>{loop.name}</b>
                  <LoopState loop={loop} />
                </Link>

                {loop.stats ? (
                  <dl className={styles.loopStats}>
                    <div>
                      <dt>Ticks</dt>
                      <dd>{loop.stats.ticks.toLocaleString("en-US")}</dd>
                    </div>
                    <div>
                      <dt>Average</dt>
                      <dd>{(loop.stats.averageMicros / 1000).toFixed(2)} ms</dd>
                    </div>
                    <div>
                      <dt>Memory</dt>
                      <dd>{megabytes(loop.stats.memory)}</dd>
                    </div>
                  </dl>
                ) : (
                  loop.lastError && <p className={styles.loopError}>{loop.lastError}</p>
                )}

                <div className={styles.loopFoot}>
                  <small>
                    {loop.tickRate} ticks a second
                    {loop.stats ? ` · about ${monthlyCost(loop.stats.memory, price)} a month` : ""}
                  </small>

                  {loop.liveVersion !== null && (
                    <button className={styles.quietButton} type="button" onClick={() => void switchLoop(loop)}>
                      {loop.running ? "Stop" : "Start"}
                    </button>
                  )}
                </div>
              </div>
            </li>
          ))}

          <li>
            <button className={`${styles.pluginCard} ${styles.pluginNew}`} type="button" onClick={() => modal.current?.showModal()}>
              + New loop
            </button>
          </li>
        </ul>
      )}

      <section className={styles.console} aria-label="Logs">
        <div className={styles.consoleBar}>
          <h2>Logs</h2>
          <button type="button" aria-pressed={!onlyErrors} onClick={() => setOnlyErrors(false)}>
            All
          </button>
          <button type="button" aria-pressed={onlyErrors} onClick={() => setOnlyErrors(true)}>
            Errors
          </button>
        </div>

        {shownLogs.length === 0 ? (
          <p className={styles.logEmpty}>{onlyErrors ? "No errors, nice." : "Starts, stops, errors and anteiku.log lines show up here."}</p>
        ) : (
          <ul className={styles.logList}>
            {shownLogs.map((line, index) => (
              <li key={index} className={line.failed ? styles.logFailed : ""}>
                <time dateTime={line.at}>{new Date(line.at).toLocaleTimeString("en-US", { timeStyle: "short" })}</time>
                <span>{line.loop}</span>
                <code>{line.message}</code>
              </li>
            ))}
          </ul>
        )}
      </section>

      <dialog ref={modal} className={styles.smallModal} aria-label="New loop">
        <h3>New loop</h3>

        <form onSubmit={create}>
          <input aria-label="Name" placeholder="world" maxLength={64} spellCheck={false} required value={name} onChange={(event) => setName(event.target.value)} />
          <input aria-label="Ticks a second" type="number" min={1} max={plan?.maxTickRate ?? 60} required value={rate} onChange={(event) => setRate(event.target.valueAsNumber)} />

          {problem && <p className={styles.error}>{problem}</p>}

          <div className={styles.modalActions}>
            <button className={styles.quietButton} type="button" disabled={pending} onClick={() => modal.current?.close()}>
              Cancel
            </button>
            <button className="button" type="submit" disabled={pending}>
              {pending ? "Creating..." : "Create"}
            </button>
          </div>
        </form>
      </dialog>
    </>
  );
}
