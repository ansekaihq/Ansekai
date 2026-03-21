"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useCallback, useEffect, useRef, useState } from "react";

import styles from "../../game.module.css";
import { CodeArea } from "./code-area";

type Handler = { kind: string; name: string; public: boolean; everySeconds: number };

type Plugin = {
  name: string;
  enabled: boolean;
  liveVersion: number | null;
  source: string;
  handlers: Handler[];
  versions: { version: number; createdAt: string }[];
};

type TestResult = { outcome: string; value: unknown; code: string; error: string; logs: string[]; micros: number };

const outcomes: Record<string, string> = {
  done: "Finished",
  failed: "Stopped with anteiku.fail",
  crashed: "Crashed",
  timeout: "Ran out of time",
  memory: "Ran out of memory",
};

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
  const [sure, setSure] = useState(false);
  const [rpcName, setRpcName] = useState("");
  const [playerId, setPlayerId] = useState("");
  const [params, setParams] = useState("{}");
  const [result, setResult] = useState<TestResult | null>(null);
  const text = useRef("");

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
        setPlugin(body.plugin);
        setStart(body.plugin.source);
      })
      .catch(() => {});

    return () => controller.abort();
  }, [gameId, pluginId, router]);

  const save = useCallback(async () => {
    const { response } = await post("save", { source: text.current });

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
    if (!sure) {
      setSure(true);
      return;
    }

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

  return (
    <>
      <Link className={styles.back} href={`/dashboard/games/${gameId}/plugins`} data-iris="off">
        ← All plugins
      </Link>

      <div className={styles.titleRow}>
        <h1 className={styles.title}>{plugin.name}</h1>

        <span className={plugin.liveVersion === null ? styles.accessTag : plugin.enabled ? `${styles.accessTag} ${styles.accessPublic}` : `${styles.accessTag} ${styles.accessServer}`}>
          {plugin.liveVersion === null ? "Draft" : plugin.enabled ? `Live v${plugin.liveVersion}` : "Off"}
        </span>
      </div>

      <section className={styles.card}>
        <CodeArea
          start={start}
          onChange={(value) => {
            text.current = value;
            setChanged(true);
          }}
          onSave={saveNow}
        />

        {problem && <p className={styles.codeError}>{problem}</p>}

        <div className={styles.editorBar}>
          <span className={`${styles.pushLeft} ${notice ? styles.ok : ""}`} role="status">
            {notice ?? (changed ? "Not saved yet" : "")}
          </span>

          <button className={styles.quietButton} type="button" disabled={pending} onClick={saveNow}>
            Save draft
          </button>
          <button className="button" type="button" disabled={pending} onClick={publish}>
            Publish
          </button>
        </div>
      </section>

      <section className={styles.card}>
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
            Player id
            <input spellCheck={false} placeholder="From the Users page" value={playerId} onChange={(event) => setPlayerId(event.target.value)} />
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
            <small>{(result.micros / 1000).toFixed(2)} ms</small>
            {result.outcome === "done" && <pre>{JSON.stringify(result.value, null, 2)}</pre>}
            {result.error && <pre>{result.error}</pre>}
            {result.logs.length > 0 && <pre>{result.logs.join("\n")}</pre>}
          </div>
        )}
      </section>

      <section className={styles.card}>
        <h2>Versions</h2>

        {plugin.versions.length === 0 ? (
          <p className={styles.none}>Publish to create the first version.</p>
        ) : (
          <ul className={styles.versions} aria-label="Versions">
            {plugin.versions.map((item) => (
              <li key={item.version}>
                <b>v{item.version}</b>
                <small>{new Date(item.createdAt).toLocaleString("en-US", { dateStyle: "medium", timeStyle: "short" })}</small>

                {item.version === plugin.liveVersion ? (
                  <span className={`${styles.accessTag} ${styles.accessPublic}`}>Live</span>
                ) : (
                  <button className={styles.quietButton} type="button" disabled={pending} onClick={() => rollback(item.version)}>
                    Go back
                  </button>
                )}
              </li>
            ))}
          </ul>
        )}

        <div className={styles.editorBar}>
          {plugin.liveVersion !== null && (
            <button className={styles.quietButton} type="button" disabled={pending} onClick={toggle}>
              {plugin.enabled ? "Turn off" : "Turn on"}
            </button>
          )}

          <button className={styles.dangerButton} type="button" disabled={pending} onClick={remove}>
            {sure ? "Delete for good" : "Delete plugin"}
          </button>
        </div>
      </section>
    </>
  );
}
