"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useEffect, useRef, useState, type FormEvent } from "react";

import { pluginTemplates } from "@/lib/plugin-templates";

import styles from "../game.module.css";

type Plugin = {
  id: string;
  name: string;
  enabled: boolean;
  liveVersion: number | null;
  handlers: { kind: string; name: string }[];
};

type Log = { plugin: string; failed: boolean; message: string; at: string };

const refreshMs = 10000;

function stateOf(plugin: Plugin) {
  if (plugin.liveVersion === null) {
    return { label: "Draft", tone: styles.accessTag };
  }

  return plugin.enabled ? { label: `Live v${plugin.liveVersion}`, tone: `${styles.accessTag} ${styles.accessPublic}` } : { label: "Off", tone: `${styles.accessTag} ${styles.accessServer}` };
}

function handlersOf(plugin: Plugin) {
  if (plugin.handlers.length === 0) {
    return "Nothing published yet";
  }

  return plugin.handlers.map((handler) => handler.name).join(", ");
}

export function PluginList({ gameId }: { gameId: string }) {
  const router = useRouter();
  const modal = useRef<HTMLDialogElement>(null);
  const [plugins, setPlugins] = useState<Plugin[] | null>(null);
  const [logs, setLogs] = useState<Log[]>([]);
  const [failed, setFailed] = useState(false);
  const [name, setName] = useState("");
  const [template, setTemplate] = useState(pluginTemplates[0]?.id);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);

  useEffect(() => {
    const controller = new AbortController();

    const load = () => {
      fetch(`/api/game/plugins?${new URLSearchParams({ id: gameId })}`, { signal: controller.signal })
        .then(async (response) => {
          if (!response.ok) {
            throw new Error(`Loading failed with ${response.status}`);
          }

          const body = (await response.json()) as { plugins: Plugin[]; logs: Log[] };

          setPlugins(body.plugins);
          setLogs(body.logs);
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
      <section className={styles.card}>
        <div className={styles.cardHead}>
          <h2>Your plugins</h2>
          <button className={styles.addRule} type="button" onClick={() => modal.current?.showModal()}>
            + New plugin
          </button>
        </div>

        {failed && <p className={styles.error}>Couldn&apos;t load the plugins. Try again.</p>}
        {plugins?.length === 0 && <p className={styles.none}>No plugins yet. Start with a shop or a daily reward.</p>}

        {plugins && plugins.length > 0 && (
          <ul className={styles.playerPick} aria-label="Plugins">
            {plugins.map((plugin) => {
              const state = stateOf(plugin);

              return (
                <li key={plugin.id}>
                  <Link className={styles.dataRow} href={`/dashboard/games/${gameId}/plugins/${plugin.id}`} data-iris="off">
                    <code>{plugin.name}</code>
                    <code>{handlersOf(plugin)}</code>
                    <span className={state.tone}>{state.label}</span>
                  </Link>
                </li>
              );
            })}
          </ul>
        )}
      </section>

      <section className={styles.card}>
        <h2>Logs</h2>

        {logs.length === 0 ? (
          <p className={styles.none}>Nothing yet. Errors and anteiku.log lines show up here.</p>
        ) : (
          <ul className={styles.logList} aria-label="Logs">
            {logs.map((line, index) => (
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
