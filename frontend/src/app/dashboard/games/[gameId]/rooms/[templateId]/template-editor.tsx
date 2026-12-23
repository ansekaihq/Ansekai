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
import { duration, type RoomPlan, type RoomTemplate } from "../room-state";
import { ConnectionSettings, modeLabels } from "./connection-settings";
import { SyncedObjects, type SyncObject } from "./synced-objects";
import { WorldSettings, type TemplateWorld } from "./world-settings";

type Template = RoomTemplate & { source: string; graph: unknown; versions: { version: number; createdAt: string }[]; world: TemplateWorld; kickSuspicion: number | null; interestRadius: number | null; syncObjects: SyncObject[] };

// What the side panel edits, it is saved with the code
type Settings = { tickRate: number; maxPlayers: number; lifetimeMinutes: number; emptyClose: number | null; matchSize: number; matchWait: number; playersOpen: boolean };

const problems: Record<string, string> = {
  invalid_tick_rate: "Pick one of the tick rates.",
  tick_rate_over_plan: "Your plan doesn't allow this tick rate.",
  invalid_max_players: "A room holds 1 to 1000 players.",
  invalid_lifetime: "A room lives from 10 seconds to a day.",
  invalid_empty_close: "Pick from 1 second to a day.",
  invalid_match_size: "A match puts 1 to 1000 players together.",
  invalid_match_wait: "Players wait 0 to 600 seconds.",
  template_not_published: "Publish this template first.",
  too_many_rooms: "Your plan can't keep more rooms open at once.",
};

function settingsOf(item: RoomTemplate): Settings {
  return {
    tickRate: item.tickRate,
    maxPlayers: item.maxPlayers,
    lifetimeMinutes: item.lifetime / 60,
    emptyClose: item.emptyClose,
    matchSize: item.matchSize,
    matchWait: item.matchWait,
    playersOpen: item.playersOpen,
  };
}

export function TemplateEditor({ gameId, templateId }: { gameId: string; templateId: string }) {
  const router = useRouter();
  const [item, setItem] = useState<Template | null>(null);
  const [plan, setPlan] = useState<RoomPlan | null>(null);
  const [rates, setRates] = useState<number[]>([]);
  const [settings, setSettings] = useState<Settings | null>(null);
  const [start, setStart] = useState<string | null>(null);
  const [notice, setNotice] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [pending, setPending] = useState(false);
  const [changed, setChanged] = useState(false);
  const [asking, setAsking] = useState(false); // A delete asks first
  const text = useRef("");
  const drawn = useRef<Graph | null>(null);
  const [startGraph, setStartGraph] = useState<Graph | null>(null);
  const [drawing, setDrawing] = useState(false); // Kumi draws on a light card
  const current = useRef<Settings | null>(null);

  const post = useCallback(
    async (path: string, body: object) => {
      const response = await fetch(`/api/game/rooms/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, templateId, ...body }),
      });

      return { response, answer: (await response.json().catch(() => null)) as { error?: string; message?: string } | null };
    },
    [gameId, templateId],
  );

  const load = useCallback(async () => {
    const response = await fetch(`/api/game/room-template?${new URLSearchParams({ id: gameId, templateId })}`);

    if (!response.ok) {
      router.replace(`/dashboard/games/${gameId}/rooms`);
      return null;
    }

    const body = (await response.json()) as { template: Template; plan: RoomPlan; tickRates: number[] };

    setItem(body.template);
    setPlan(body.plan);
    setRates(body.tickRates);

    return body.template;
  }, [gameId, templateId, router]);

  useEffect(() => {
    const first = window.setTimeout(() => {
      load()
        .then((loaded) => {
          if (loaded) {
            text.current = loaded.source;
            drawn.current = readGraph(loaded.graph);
            setDrawing(drawn.current !== null);
            setStartGraph(drawn.current);
            current.current = settingsOf(loaded);
            setSettings(current.current);
            setStart(loaded.source);
          }
        })
        .catch(() => {});
    }, 0);

    return () => window.clearTimeout(first);
  }, [load]);

  function change(next: Partial<Settings>) {
    if (!current.current) {
      return;
    }

    current.current = { ...current.current, ...next };
    setSettings(current.current);
    setChanged(true);
  }

  const save = useCallback(async () => {
    const values = current.current;

    if (!values) {
      return false;
    }

    const { response, answer } = await post("templates/save", {
      source: text.current,
      graph: drawn.current,
      tickRate: values.tickRate,
      maxPlayers: values.maxPlayers,
      lifetime: Math.round(values.lifetimeMinutes * 60),
      emptyClose: values.emptyClose,
      matchSize: values.matchSize,
      matchWait: values.matchWait,
      playersOpen: values.playersOpen,
    });

    if (response.ok) {
      setChanged(false);
    } else {
      setProblem(problems[answer?.error ?? ""] ?? "Couldn't save. Try again.");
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
      if (await save()) {
        setNotice("Saved.");
        await load();
      }
    });
  }, [save, load]);

  function publish() {
    void act(async () => {
      if (!(await save())) {
        return;
      }

      const { response, answer } = await post("templates/publish", {});

      if (response.ok) {
        setNotice("Published, new rooms take this code.");
      } else {
        setProblem(answer?.error === "code_error" ? (answer.message ?? "") : "Couldn't do that. Try again.");
      }

      await load();
    });
  }

  function rollback(version: number) {
    void act(async () => {
      const { response, answer } = await post("templates/rollback", { version });

      if (response.ok) {
        setNotice(`Version ${version} is live again.`);
      } else {
        setProblem(answer?.error === "code_error" ? (answer.message ?? "") : "Couldn't do that. Try again.");
      }

      await load();
    });
  }

  function openRoom() {
    void act(async () => {
      if (!item) {
        return;
      }

      const response = await fetch("/api/game/rooms/open", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, template: item.name }),
      });

      const answer = (await response.json().catch(() => null)) as { error?: string } | null;

      if (response.ok) {
        setNotice("A room is open, the Rooms page shows it.");
      } else {
        setProblem(problems[answer?.error ?? ""] ?? "Couldn't do that. Try again.");
      }
    });
  }

  function remove() {
    setAsking(false);

    void act(async () => {
      if ((await post("templates/delete", {})).response.ok) {
        router.push(`/dashboard/games/${gameId}/rooms`);
      }
    });
  }

  if (!item || !settings || start === null) {
    return null;
  }

  return (
    <div className={styles.ideScreen}>
      <section className={`${styles.console} ${styles.ideEditor} ${drawing ? styles.lightConsole : ""}`} aria-label="Editor">
        <div className={styles.consoleBar}>
          <Link className={styles.ideBack} href={`/dashboard/games/${gameId}/rooms`} data-iris="off">
            <Arrow />
            Rooms
          </Link>

          <span className={styles.ideTitle}>
            <i className={item.liveVersion !== null ? styles.ideLive : ""} aria-hidden="true" />
            {item.name}.luau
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
          kind="room"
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

      <aside className={styles.ideSide} aria-label="Template details" data-lenis-prevent>
        <section className={styles.sideCard}>
          <div className={styles.cardHead}>
            <h2>Room</h2>
            <span className={styles.loopState}>
              <i aria-hidden="true" />
              {item.liveVersion === null ? "Draft" : `v${item.liveVersion} live`}
            </span>
          </div>

          <h3>Ticks a second</h3>

          <div className={styles.rateChips} role="group" aria-label="Ticks a second">
            {rates.map((rate) => (
              <button key={rate} type="button" aria-pressed={rate === settings.tickRate} disabled={pending || rate > (plan?.maxTickRate ?? 128)} onClick={() => change({ tickRate: rate })}>
                {rate}
              </button>
            ))}
          </div>

          {plan && plan.maxTickRate < 128 && <p className={styles.hint}>Your plan ticks up to {plan.maxTickRate} a second.</p>}

          <label className={styles.roomField}>
            <span>Players at most</span>
            <input type="number" min={1} max={1000} value={settings.maxPlayers} onChange={(event) => change({ maxPlayers: event.target.valueAsNumber || 1 })} />
          </label>

          <label className={styles.roomField}>
            <span>Lives for, in minutes</span>
            <input type="number" min={1} max={1440} step="any" value={settings.lifetimeMinutes} onChange={(event) => change({ lifetimeMinutes: event.target.valueAsNumber || 1 })} />
          </label>

          <label className={styles.roomCheck}>
            <input type="checkbox" checked={settings.emptyClose !== null} onChange={(event) => change({ emptyClose: event.target.checked ? 30 : null })} />
            <span>Close when it stays empty</span>
          </label>

          {settings.emptyClose !== null && (
            <label className={styles.roomField}>
              <span>Empty for, in seconds</span>
              <input type="number" min={1} max={86400} value={settings.emptyClose} onChange={(event) => change({ emptyClose: event.target.valueAsNumber || 1 })} />
            </label>
          )}

          <p className={styles.hint}>
            A room closes after {duration(Math.round(settings.lifetimeMinutes * 60))}, earlier when its code calls ansekai.room.close{settings.emptyClose !== null ? `, or after ${duration(settings.emptyClose)} without players` : ""}. ansekai.rooms.create can give one room another lifetime. Open rooms keep the numbers they started with.
          </p>

          <div className={styles.sideActions}>
            <button className="button" type="button" disabled={pending || item.liveVersion === null} onClick={openRoom}>
              Open a room
            </button>
          </div>

          {item.liveVersion === null && <p className={styles.hint}>Publish to open rooms from it.</p>}
        </section>

        <section className={styles.sideCard}>
          <div className={styles.cardHead}>
            <h2>Connection</h2>
            <ConnectionSettings gameId={gameId} templateId={templateId} connection={item.connection} onSaved={(connection) => setItem((current) => (current ? { ...current, connection } : current))} />
          </div>

          <p className={styles.hint}>
            Players connect over {modeLabels[item.connection.mode]}
            {item.connection.mode === "websocket" ? "" : `, a browser over WebSocket`}. New players of open rooms take a change at once.
          </p>
        </section>

        <WorldSettings
          gameId={gameId}
          templateId={templateId}
          world={item.world}
          kickSuspicion={item.kickSuspicion}
          interestRadius={item.interestRadius}
          onSaved={(world, kickSuspicion, interestRadius) => setItem((current) => (current ? { ...current, world, kickSuspicion, interestRadius } : current))}
        />

        <SyncedObjects
          gameId={gameId}
          templateId={templateId}
          objects={item.syncObjects}
          onSaved={(syncObjects) => setItem((current) => (current ? { ...current, syncObjects } : current))}
        />

        <section className={styles.sideCard}>
          <h2>Matching</h2>
          <p className={styles.hint}>
            Players that call <code>rooms.match(&quot;{item.name}&quot;)</code> wait in the closest region. A room opens when enough of them wait, or with whoever waits when the time is up.
          </p>

          <label className={styles.roomField}>
            <span>Players in a match</span>
            <input type="number" min={1} max={1000} value={settings.matchSize} onChange={(event) => change({ matchSize: event.target.valueAsNumber || 1 })} />
          </label>

          <label className={styles.roomField}>
            <span>Wait at most, in seconds</span>
            <input type="number" min={0} max={600} value={settings.matchWait} onChange={(event) => change({ matchWait: Number.isNaN(event.target.valueAsNumber) ? 0 : event.target.valueAsNumber })} />
          </label>

          <label className={styles.roomCheck}>
            <input type="checkbox" checked={settings.playersOpen} onChange={(event) => change({ playersOpen: event.target.checked })} />
            <span>Players can open rooms</span>
          </label>

          <p className={styles.hint}>
            {settings.playersOpen
              ? "rooms.create opens a room in any region of the game, every player finds it with rooms.list."
              : "Only Luau, matching and the panel open rooms of this template."}
          </p>
        </section>

        <section className={styles.sideCard}>
          <h2>From Luau</h2>
          <p className={styles.hint}>
            <code>ansekai.rooms.create(&quot;{item.name}&quot;, {"{ players = { ... }, region = \"...\" }"})</code> opens a room in a region of the game and <code>ansekai.rooms.add</code> sends more players. The game finds the room with{" "}
            <code>rooms.current()</code> and joins it with <code>rooms.join(id)</code>, a room opened without players lets every player in.
          </p>
        </section>

        <section className={styles.sideCard}>
          <h2>Versions</h2>

          {item.versions.length === 0 ? (
            <p className={styles.hint}>Every publish is kept here.</p>
          ) : (
            <ul className={styles.versions} aria-label="Versions">
              {item.versions.map((version) => (
                <li key={version.version}>
                  <b>v{version.version}</b>
                  <small>{timeAgo(version.createdAt)}</small>

                  {version.version === item.liveVersion ? (
                    <span className={`${styles.accessTag} ${styles.accessPublic}`}>Live</span>
                  ) : (
                    <button type="button" disabled={pending} onClick={() => rollback(version.version)}>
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

            {asking && <ConfirmDialog title="Delete this template?" subject={`${item.name}.luau`} text="Its code and every version are gone for good. Open rooms keep running until they close." action="Delete" onClose={() => setAsking(false)} onConfirm={remove} />}
          </div>
        </section>
      </aside>
    </div>
  );
}
