"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useCallback, useEffect, useRef, useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { timeAgo } from "@/lib/format";
import { readGraph, type Graph } from "@/lib/kumi/graph";

import { ScriptArea } from "../../script-area";
import styles from "../../game.module.css";
import { LoopState, megabytes, monthlyCost, type LoopPlan, type LoopSummary } from "../loop-state";

type Loop = LoopSummary & { source: string; graph: unknown; versions: { version: number; createdAt: string }[] };

type TestResult = { outcome: string; message: string; logs: string[]; micros: number; memory: number };

const refreshMs = 2000;
const rates = [1, 5, 10, 20, 30, 60];

const outcomes: Record<string, string> = {
  done: "Finished",
  failed: "Stopped with ansekai.fail",
  crashed: "Crashed",
  timeout: "Ran out of time",
  memory: "Ran out of memory",
};

const problems: Record<string, string> = {
  not_published: "Publish this loop first.",
  too_many_running: "Your plan can't run more loops at once.",
  tick_rate_over_plan: "Your plan doesn't allow this tick rate.",
};

export function LoopEditor({ gameId, loopId }: { gameId: string; loopId: string }) {
  const router = useRouter();
  const [loop, setLoop] = useState<Loop | null>(null);
  const [plan, setPlan] = useState<LoopPlan | null>(null);
  const [price, setPrice] = useState(0);
  const [start, setStart] = useState<string | null>(null);
  const [notice, setNotice] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [pending, setPending] = useState(false);
  const [changed, setChanged] = useState(false);
  const [asking, setAsking] = useState(false); // A delete asks first
  const [result, setResult] = useState<TestResult | null>(null);
  const text = useRef("");
  const drawn = useRef<Graph | null>(null);
  const [startGraph, setStartGraph] = useState<Graph | null>(null);
  const [drawing, setDrawing] = useState(false); // Kumi draws on a light card

  const post = useCallback(
    async (path: string, body: object) => {
      const response = await fetch(`/api/game/loops/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, loopId, ...body }),
      });

      return { response, answer: (await response.json().catch(() => null)) as { error?: string; message?: string } | null };
    },
    [gameId, loopId],
  );

  const load = useCallback(
    async (signal?: AbortSignal) => {
      const response = await fetch(`/api/game/loop?${new URLSearchParams({ id: gameId, loopId })}`, { signal });

      if (!response.ok) {
        router.replace(`/dashboard/games/${gameId}/loops`);
        return null;
      }

      const body = (await response.json()) as { loop: Loop; plan: LoopPlan; dollarsPerMegabyteMinute: number };

      setLoop(body.loop);
      setPlan(body.plan);
      setPrice(body.dollarsPerMegabyteMinute);

      return body.loop;
    },
    [gameId, loopId, router],
  );

  useEffect(() => {
    const controller = new AbortController();

    // The editor keeps its text, only the numbers of the running loop move
    const first = window.setTimeout(() => {
      load(controller.signal)
        .then((loaded) => {
          if (loaded) {
            text.current = loaded.source;
            drawn.current = readGraph(loaded.graph);
            setDrawing(drawn.current !== null);
            setStartGraph(drawn.current);
            setStart(loaded.source);
          }
        })
        .catch(() => {});
    }, 0);

    const timer = window.setInterval(() => void load(controller.signal).catch(() => {}), refreshMs);

    return () => {
      window.clearTimeout(first);
      window.clearInterval(timer);
      controller.abort();
    };
  }, [load]);

  const save = useCallback(async () => {
    const { response } = await post("save", { source: text.current, graph: drawn.current });

    if (response.ok) {
      setChanged(false);
    }

    return response.ok;
  }, [post]);

  async function act(work: () => Promise<void>) {
    setPending(true);
    setProblem(null);
    setNotice(null);

    try {
      await work();
    } catch {
      setProblem("Can't reach the server. Check your connection.");
    }

    setPending(false);
  }

  const saveNow = useCallback(() => {
    void act(async () => {
      setNotice((await save()) ? "Saved." : null);
    });
  }, [save]);

  function send(path: string, body: object, done: string) {
    void act(async () => {
      const { response, answer } = await post(path, body);

      if (response.ok) {
        setNotice(done);
      } else {
        setProblem(answer?.error === "code_error" ? (answer.message ?? "") : (problems[answer?.error ?? ""] ?? "Couldn't do that. Try again."));
      }

      await load();
    });
  }

  function publish() {
    void act(async () => {
      await save();

      const { response, answer } = await post("publish", {});

      if (response.ok) {
        setNotice(loop?.running ? "Published, the running loop moved to this code." : "Published.");
      } else {
        setProblem(answer?.error === "code_error" ? (answer.message ?? "") : "Couldn't do that. Try again.");
      }

      await load();
    });
  }

  function test() {
    void act(async () => {
      setResult(null);

      const response = await fetch("/api/game/loops/test", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, loopId, source: text.current }),
      });

      const body = (await response.json().catch(() => null)) as (TestResult & { error?: string }) | null;

      if (response.ok && body) {
        setResult(body);
      } else {
        setProblem(body?.error === "code_error" ? (body.message ?? "") : "Couldn't do that. Try again.");
      }
    });
  }

  function remove() {
    setAsking(false);

    void act(async () => {
      if ((await post("delete", {})).response.ok) {
        router.push(`/dashboard/games/${gameId}/loops`);
      }
    });
  }

  if (!loop || start === null) {
    return null;
  }

  return (
    <div className={styles.ideScreen}>
      <section className={`${styles.console} ${styles.ideEditor} ${drawing ? styles.lightConsole : ""}`} aria-label="Editor">
        <div className={styles.consoleBar}>
          <Link className={styles.ideBack} href={`/dashboard/games/${gameId}/loops`} data-iris="off">
            <Arrow />
            Loops
          </Link>

          <span className={styles.ideTitle}>
            <i className={loop.running ? styles.ideLive : ""} aria-hidden="true" />
            {loop.name}.luau
            <small role="status">{notice ?? (changed ? "Not saved yet" : "")}</small>
          </span>

          <button className={styles.ideSave} type="button" disabled={pending} onClick={saveNow}>
            Save draft
          </button>
          <button className={styles.ideRun} type="button" disabled={pending} onClick={publish}>
            Publish
          </button>
        </div>

        <ScriptArea
          start={start}
          graph={startGraph}
          kind="loop"
          error={problem}
          onChange={(value, graph) => {
            text.current = value;
            drawn.current = graph;
            setDrawing(graph !== null);
            setChanged(true);
          }}
          onSave={saveNow}
        />

        {problem && <p className={styles.codeError}>{problem}</p>}
      </section>

      <aside className={styles.ideSide} aria-label="Loop details" data-lenis-prevent>
        <section className={styles.sideCard}>
          <div className={styles.cardHead}>
            <h2>Run</h2>
            <LoopState loop={loop} />
          </div>

          <h3>Ticks a second</h3>

          <div className={styles.rateChips} role="group" aria-label="Ticks a second">
            {rates.map((rate) => (
              <button key={rate} type="button" aria-pressed={rate === loop.tickRate} disabled={pending || rate > (plan?.maxTickRate ?? 60)} onClick={() => send("rate", { tickRate: rate }, `${rate} ticks a second.`)}>
                {rate}
              </button>
            ))}
          </div>

          {loop.stats && (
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
              <div>
                <dt>Skipped</dt>
                <dd>{loop.stats.skipped.toLocaleString("en-US")}</dd>
              </div>
              <div>
                <dt>Errors</dt>
                <dd>{loop.stats.errors.toLocaleString("en-US")}</dd>
              </div>
              <div>
                <dt>In a month</dt>
                <dd>{monthlyCost(loop.stats.memory, price)}</dd>
              </div>
            </dl>
          )}

          {loop.lastError && <p className={styles.loopError}>{loop.lastError}</p>}

          <div className={styles.sideActions}>
            {loop.running ? (
              <button className={styles.dangerButton} type="button" disabled={pending} onClick={() => send("stop", {}, "Stopped.")}>
                Stop
              </button>
            ) : (
              <button className="button" type="button" disabled={pending || loop.liveVersion === null} onClick={() => send("start", {}, "Started.")}>
                Start
              </button>
            )}
          </div>

          {loop.liveVersion === null && <p className={styles.hint}>Publish to start it.</p>}
        </section>

        <section className={styles.sideCard}>
          <h2>Try it</h2>
          <p className={styles.hint}>Runs the text in the editor for one start and one tick on real data, then undoes every change.</p>

          <button className={styles.quietButton} type="button" disabled={pending} onClick={test}>
            Run one tick
          </button>

          {result && (
            <div className={styles.testResult} aria-label="Result">
              <b>
                {outcomes[result.outcome]}
                {result.outcome === "failed" ? `: ${result.message}` : ""}
              </b>{" "}
              <small>
                {(result.micros / 1000).toFixed(2)} ms · {megabytes(result.memory)} · test run, nothing was saved
              </small>
              {result.outcome !== "done" && result.outcome !== "failed" && <pre>{result.message}</pre>}
              {result.logs.length > 0 && <pre>{result.logs.join("\n")}</pre>}
            </div>
          )}
        </section>

        <section className={styles.sideCard}>
          <h2>Versions</h2>

          {loop.versions.length === 0 ? (
            <p className={styles.hint}>Every publish is kept here.</p>
          ) : (
            <ul className={styles.versions} aria-label="Versions">
              {loop.versions.map((item) => (
                <li key={item.version}>
                  <b>v{item.version}</b>
                  <small>{timeAgo(item.createdAt)}</small>

                  {item.version === loop.liveVersion ? (
                    <span className={`${styles.accessTag} ${styles.accessPublic}`}>Live</span>
                  ) : (
                    <button type="button" disabled={pending} onClick={() => send("rollback", { version: item.version }, `Version ${item.version} is live again.`)}>
                      Go back
                    </button>
                  )}
                </li>
              ))}
            </ul>
          )}
        </section>

        <section className={styles.sideCard}>
          <div className={styles.sideActions}>
            <button className={styles.dangerButton} type="button" disabled={pending} onClick={() => setAsking(true)}>
              Delete
            </button>

            {asking && <ConfirmDialog title="Delete this loop?" subject={`${loop.name}.luau`} text="It stops at once, its code and every version are gone for good." action="Delete" onClose={() => setAsking(false)} onConfirm={remove} />}
          </div>
        </section>
      </aside>
    </div>
  );
}
