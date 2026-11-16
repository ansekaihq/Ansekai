"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useCallback, useEffect, useRef, useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import type { ModuleConfig } from "@/lib/auth";
import { playerName, timeAgo } from "@/lib/format";
import { readGraph, type Graph } from "@/lib/kumi/graph";

import { ScriptArea } from "../../script-area";
import styles from "../../game.module.css";
import { OwnSettings } from "./own-settings";

type Handler = { kind: string; name: string; public: boolean; everySeconds: number };

type Plugin = {
  name: string;
  enabled: boolean;
  liveVersion: number | null;
  source: string;
  graph: unknown; // The Kumi graph, null for code written by hand
  handlers: Handler[];
  versions: { version: number; createdAt: string }[];
  ownSettings: boolean;
  settings: ModuleConfig; // Its own, or the ones of the module it follows
  webSdk: boolean;
};

type Player = { id: string; email: string };

type TestResult = { outcome: string; value: unknown; code: string; error: string; logs: string[]; micros: number };

const outcomes: Record<string, string> = {
  done: "Finished",
  failed: "Stopped with ansekai.fail",
  crashed: "Crashed",
  timeout: "Ran out of time",
  memory: "Ran out of memory",
};

const kinds: Record<string, string> = { rpc: "call", hook: "event", job: "timer" };

function every(seconds: number) {
  return seconds % 3600 === 0 ? `every ${seconds / 3600} h` : `every ${Math.round(seconds / 60)} min`;
}

function nameOfError(error?: string) {
  return error === "rpc_taken" ? "Another plugin of this game has an rpc with the same name." : "Couldn't do that. Try again.";
}

export function PluginEditor({ gameId, pluginId }: { gameId: string; pluginId: string }) {
  const router = useRouter();
  const [plugin, setPlugin] = useState<Plugin | null>(null);
  const [start, setStart] = useState<string | null>(null);
  const [notice, setNotice] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [pending, setPending] = useState(false);
  const [changed, setChanged] = useState(false);
  const [asking, setAsking] = useState(false); // A delete asks first
  const [rpcName, setRpcName] = useState("");
  const [playerId, setPlayerId] = useState("");
  const [params, setParams] = useState("{}");
  const [result, setResult] = useState<TestResult | null>(null);
  const [players, setPlayers] = useState<Player[]>([]);
  const text = useRef("");
  const drawn = useRef<Graph | null>(null);
  const [startGraph, setStartGraph] = useState<Graph | null>(null);
  const [drawing, setDrawing] = useState(false); // Kumi draws on a light card

  const post = useCallback(
    async (path: string, body: object) => {
      const response = await fetch(`/api/game/plugins/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, pluginId, ...body }),
      });

      return { response, answer: (await response.json().catch(() => null)) as { error?: string; message?: string } | null };
    },
    [gameId, pluginId],
  );

  const load = useCallback(async () => {
    const response = await fetch(`/api/game/plugin?${new URLSearchParams({ id: gameId, pluginId })}`);

    if (!response.ok) {
      router.replace(`/dashboard/games/${gameId}/plugins`);
      return null;
    }

    const body = (await response.json()) as { plugin: Plugin };

    setPlugin(body.plugin);

    return body.plugin;
  }, [gameId, pluginId, router]);

  useEffect(() => {
    const controller = new AbortController();

    fetch(`/api/game/plugin?${new URLSearchParams({ id: gameId, pluginId })}`, { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) {
          router.replace(`/dashboard/games/${gameId}/plugins`);
          return;
        }

        const body = (await response.json()) as { plugin: Plugin };

        text.current = body.plugin.source;
        drawn.current = readGraph(body.plugin.graph);
        setDrawing(drawn.current !== null);
        setStartGraph(drawn.current);
        setPlugin(body.plugin);
        setStart(body.plugin.source);
      })
      .catch(() => {});

    fetch(`/api/game/players?${new URLSearchParams({ id: gameId })}`, { signal: controller.signal })
      .then(async (response) => {
        if (response.ok) {
          const answer = (await response.json()) as { players: Player[] };

          setPlayers(answer.players.map((player) => ({ ...player, email: playerName(player) })));
        }
      })
      .catch(() => {});

    return () => controller.abort();
  }, [gameId, pluginId, router]);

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

  function publish() {
    void act(async () => {
      await save();

      const { response, answer } = await post("publish", {});

      if (response.ok) {
        setNotice("Published, clients run this code now.");
        await load();
      } else {
        setProblem(answer?.error === "code_error" ? (answer.message ?? "") : nameOfError(answer?.error));
      }
    });
  }

  function rollback(version: number) {
    void act(async () => {
      const { response, answer } = await post("rollback", { version });

      if (response.ok) {
        setNotice(`Version ${version} is live again, your draft stayed in the editor.`);
        await load();
      } else {
        setProblem(answer?.error === "code_error" ? (answer.message ?? "") : nameOfError(answer?.error));
      }
    });
  }

  function toggle() {
    void act(async () => {
      if ((await post("enable", { enabled: !plugin?.enabled })).response.ok) {
        await load();
      }
    });
  }

  function remove() {
    setAsking(false);

    void act(async () => {
      if ((await post("delete", {})).response.ok) {
        router.push(`/dashboard/games/${gameId}/plugins`);
      }
    });
  }

  function test() {
    void act(async () => {
      setResult(null);

      let values: unknown;

      try {
        values = JSON.parse(params);
      } catch {
        setProblem("The params aren't valid JSON.");
        return;
      }

      const response = await fetch("/api/game/plugins/test", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, pluginId, source: text.current, name: rpcName.trim(), playerId: playerId.trim(), params: values }),
      });

      const body = (await response.json().catch(() => null)) as (TestResult & { error?: string; message?: string }) | null;

      if (response.ok && body) {
        setResult(body);
      } else if (body?.error === "code_error") {
        setProblem(body.message ?? "");
      } else {
        setProblem(body?.error === "player_not_found" ? "This game has no player with that id." : nameOfError(body?.error));
      }
    });
  }

  if (!plugin || start === null) {
    return null;
  }

  const rpcs = plugin.handlers.filter((handler) => handler.kind === "rpc");
  const on = plugin.liveVersion !== null && plugin.enabled;

  return (
    <div className={styles.ideScreen}>
      <section className={`${styles.console} ${styles.ideEditor} ${drawing ? styles.lightConsole : ""}`} aria-label="Editor">
        <div className={styles.consoleBar}>
          <Link className={styles.ideBack} href={`/dashboard/games/${gameId}/plugins`} data-iris="off">
            <Arrow />
            Plugins
          </Link>

          <span className={styles.ideTitle}>
            <i className={on ? styles.ideLive : ""} aria-hidden="true" />
            {plugin.name}.luau
            <small role="status">{notice ?? (changed ? "Not saved yet" : "")}</small>
          </span>

          <span className={plugin.liveVersion === null ? styles.accessTag : on ? `${styles.accessTag} ${styles.accessPublic}` : `${styles.accessTag} ${styles.accessServer}`}>
            {plugin.liveVersion === null ? "Draft" : on ? `Live v${plugin.liveVersion}` : "Off"}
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
          kind="plugin"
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

      <aside className={styles.ideSide} aria-label="Plugin details" data-lenis-prevent>
        <section className={styles.sideCard}>
          <h2>Try it</h2>
          <p className={styles.hint}>Runs the text in the editor on real data, then undoes every change.</p>

          <div className={styles.testGrid}>
            <label>
              Function
              <input list="rpc-names" spellCheck={false} placeholder="hello" value={rpcName} onChange={(event) => setRpcName(event.target.value)} />
              <datalist id="rpc-names">
                {rpcs.map((handler) => (
                  <option key={handler.name} value={handler.name} />
                ))}
              </datalist>
            </label>

            <label>
              Player
              <select value={playerId} onChange={(event) => setPlayerId(event.target.value)}>
                <option value="">No player</option>
                {players.map((item) => (
                  <option key={item.id} value={item.id}>
                    {item.email}
                  </option>
                ))}
              </select>
            </label>

            <label>
              Params as JSON
              <input spellCheck={false} value={params} onChange={(event) => setParams(event.target.value)} />
            </label>
          </div>

          <button className="button" type="button" disabled={pending || !rpcName.trim()} onClick={test}>
            Run
          </button>

          {result && (
            <div className={styles.testResult} aria-label="Result">
              <b>
                {outcomes[result.outcome]}
                {result.code ? `: ${result.code}` : ""}
              </b>{" "}
              <small>{(result.micros / 1000).toFixed(2)} ms · test run, nothing was saved</small>
              {result.outcome === "done" && <pre>{JSON.stringify(result.value, null, 2)}</pre>}
              {result.error && <pre>{result.error}</pre>}
              {result.logs.length > 0 && <pre>{result.logs.join("\n")}</pre>}
            </div>
          )}
        </section>

        <section className={styles.sideCard}>
          <h2>What it offers</h2>

          {plugin.handlers.length === 0 ? (
            <p className={styles.hint}>Publish to see what clients can call.</p>
          ) : (
            <ul className={styles.offers}>
              {plugin.handlers.map((handler) => (
                <li key={`${handler.kind}${handler.name}`}>
                  <code>{handler.name}</code>
                  <small>{handler.kind === "job" ? every(handler.everySeconds) : `${handler.public ? "public " : ""}${kinds[handler.kind]}`}</small>
                </li>
              ))}
            </ul>
          )}
        </section>

        <OwnSettings gameId={gameId} pluginId={pluginId} own={plugin.ownSettings} settings={plugin.settings} webSdk={plugin.webSdk} />

        <section className={styles.sideCard}>
          <h2>Versions</h2>

          {plugin.versions.length === 0 ? (
            <p className={styles.hint}>Every publish is kept here.</p>
          ) : (
            <ul className={styles.versions} aria-label="Versions">
              {plugin.versions.map((item) => (
                <li key={item.version}>
                  <b>v{item.version}</b>
                  <small>{timeAgo(item.createdAt)}</small>

                  {item.version === plugin.liveVersion ? (
                    <span className={`${styles.accessTag} ${styles.accessPublic}`}>Live</span>
                  ) : (
                    <button type="button" disabled={pending} onClick={() => rollback(item.version)}>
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
            {plugin.liveVersion !== null && (
              <button className={styles.quietButton} type="button" disabled={pending} onClick={toggle}>
                {plugin.enabled ? "Turn off" : "Turn on"}
              </button>
            )}

            <button className={styles.dangerButton} type="button" disabled={pending} onClick={() => setAsking(true)}>
              Delete
            </button>

            {asking && <ConfirmDialog title="Delete this plugin?" subject={`${plugin.name}.luau`} text="Its rpcs, hooks and timers stop at once, its code and every version are gone for good." action="Delete" onClose={() => setAsking(false)} onConfirm={remove} />}
          </div>
        </section>
      </aside>
    </div>
  );
}
