"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useEffect, useRef, useState, type FormEvent } from "react";

import { timeAgo, toneOf } from "@/lib/format";
import { pluginTemplates } from "@/lib/plugin-templates";

import styles from "../game.module.css";

type Plugin = {
  id: string;
  name: string;
  enabled: boolean;
  liveVersion: number | null;
  updatedAt: string;
  handlers: { kind: string; name: string }[];
};

type Log = { plugin: string; failed: boolean; message: string; at: string };
type Runs = { runs: number; errors: number; micros: number };

const refreshMs = 10000;
const kinds: Record<string, string> = { rpc: "call", hook: "event", job: "timer" };

function stateOf(plugin: Plugin) {
  if (plugin.liveVersion === null) {
    return { label: "Draft", tone: styles.accessTag };
  }

  return plugin.enabled ? { label: `Live v${plugin.liveVersion}`, tone: `${styles.accessTag} ${styles.accessPublic}` } : { label: "Off", tone: `${styles.accessTag} ${styles.accessServer}` };
}

export function PluginList({ gameId }: { gameId: string }) {
  const router = useRouter();
  const modal = useRef<HTMLDialogElement>(null);
  const [plugins, setPlugins] = useState<Plugin[] | null>(null);
  const [logs, setLogs] = useState<Log[]>([]);
  const [runs, setRuns] = useState<Runs | null>(null);
  const [onlyErrors, setOnlyErrors] = useState(false);
  const [failed, setFailed] = useState(false);
  const [name, setName] = useState("");
  const [template, setTemplate] = useState("empty");
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);

  const shownLogs = onlyErrors ? logs.filter((line) => line.failed) : logs;
  const live = plugins?.filter((plugin) => plugin.liveVersion !== null && plugin.enabled).length ?? 0;
  const average = runs && runs.runs > 0 ? runs.micros / runs.runs / 1000 : 0;

  useEffect(() => {
    const controller = new AbortController();

    const load = () => {
      Promise.all([fetch(`/api/game/plugins?${new URLSearchParams({ id: gameId })}`, { signal: controller.signal }), fetch(`/api/game/usage?${new URLSearchParams({ id: gameId })}`, { signal: controller.signal })])
        .then(async ([list, usage]) => {
          if (!list.ok || !usage.ok) {
            throw new Error("Loading failed");
          }

          const body = (await list.json()) as { plugins: Plugin[]; logs: Log[] };

          setPlugins(body.plugins);
          setLogs(body.logs);
          setRuns(((await usage.json()) as { plugins: Runs }).plugins);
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

  function start(id: string) {
    setTemplate(id);
    setProblem(null);
    modal.current?.showModal();
  }

  async function create(event: FormEvent) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch("/api/game/plugins/create", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, name: name.trim(), source: pluginTemplates.find((item) => item.id === template)?.source ?? "" }),
      });

      const body = (await response.json().catch(() => null)) as { id?: string; error?: string } | null;

      if (response.ok && body?.id) {
        // The page stays alive behind the next one, an open modal would keep blocking it
        modal.current?.close();
        setName("");
        setPending(false);
        router.push(`/dashboard/games/${gameId}/plugins/${body.id}`);
        return;
      }

      setProblem(body?.error === "name_taken" ? "A plugin has this name already." : body?.error === "invalid_name" ? "Names use letters, digits and _ - . : only." : body?.error === "too_many_plugins" ? "A game can have 50 plugins." : "Couldn't do that. Try again.");
    } catch {
      setProblem("Couldn't do that. Try again.");
    }

    setPending(false);
  }

  return (
    <>
      <dl className={`${styles.stats} ${styles.statsFour}`}>
        <div>
          <dd>
            {live}
            {plugins ? ` / ${plugins.length}` : ""}
          </dd>
          <dt>Live plugins</dt>
        </div>
        <div>
          <dd>{runs?.runs.toLocaleString("en-US") ?? "–"}</dd>
          <dt>Runs this month</dt>
        </div>
        <div>
          <dd>{runs?.errors.toLocaleString("en-US") ?? "–"}</dd>
          <dt>Errors</dt>
        </div>
        <div>
          <dd>{average.toFixed(2)} ms</dd>
          <dt>Average run</dt>
        </div>
      </dl>

      {failed && <p className={styles.error}>Couldn&apos;t load the plugins. Try again.</p>}

      {plugins?.length === 0 && (
        <section className={styles.card}>
          <h2>Start with something real</h2>
          <p className={styles.hint}>Each one is working code that you can change.</p>

          <div className={styles.starters}>
            {pluginTemplates.map((item) => (
              <button key={item.id} type="button" onClick={() => start(item.id)}>
                <b>{item.label}</b>
                <small>{item.text}</small>
              </button>
            ))}
          </div>
        </section>
      )}

      {plugins && plugins.length > 0 && (
        <ul className={styles.pluginGrid} aria-label="Plugins">
          {plugins.map((plugin) => {
            const state = stateOf(plugin);

            return (
              <li key={plugin.id}>
                <Link className={styles.pluginCard} href={`/dashboard/games/${gameId}/plugins/${plugin.id}`} data-iris="off">
                  <span className={styles.pluginTop}>
                    <span className={styles.pluginMark} style={{ background: toneOf(plugin.name) }} aria-hidden="true">
                      {plugin.name[0]?.toUpperCase()}
                    </span>
                    <b>{plugin.name}</b>
                    <span className={state.tone}>{state.label}</span>
                  </span>

                  <ul className={styles.chips}>
                    {plugin.handlers.slice(0, 5).map((handler) => (
                      <li key={`${handler.kind}${handler.name}`}>
                        <i>{kinds[handler.kind]}</i>
                        {handler.name}
                      </li>
                    ))}
                    {plugin.handlers.length > 5 && <li>+{plugin.handlers.length - 5}</li>}
                    {plugin.handlers.length === 0 && <li>Not published yet</li>}
                  </ul>

                  <span className={styles.pluginFoot}>Updated {timeAgo(plugin.updatedAt).toLowerCase()}</span>
                </Link>
              </li>
            );
          })}

          <li>
            <button className={`${styles.pluginCard} ${styles.pluginNew}`} type="button" onClick={() => start("empty")}>
              + New plugin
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
          <p className={styles.logEmpty}>{onlyErrors ? "No errors, nice." : "Errors and anteiku.log lines show up here."}</p>
        ) : (
          <ul className={styles.logList}>
            {shownLogs.map((line, index) => (
              <li key={index} className={line.failed ? styles.logFailed : ""}>
                <time dateTime={line.at}>{new Date(line.at).toLocaleTimeString("en-US", { timeStyle: "short" })}</time>
                <span>{line.plugin}</span>
                <code>{line.message}</code>
              </li>
            ))}
          </ul>
        )}
      </section>

      <dialog ref={modal} className={styles.smallModal} aria-label="New plugin">
        <h3>New plugin</h3>

        <form onSubmit={create}>
          <input aria-label="Name" placeholder="shop" maxLength={64} spellCheck={false} required value={name} onChange={(event) => setName(event.target.value)} />

          <div className={styles.deliveries} role="radiogroup" aria-label="Start from">
            {pluginTemplates.map((item) => (
              <button key={item.id} type="button" role="radio" aria-checked={item.id === template} onClick={() => setTemplate(item.id)}>
                <b>{item.label}</b>
                <small>{item.text}</small>
              </button>
            ))}
          </div>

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
