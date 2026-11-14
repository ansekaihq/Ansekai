"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useCallback, useEffect, useRef, useState, type FormEvent } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { timeAgo, toneOf } from "@/lib/format";
import { roomStarter } from "@/lib/starter-code";

import styles from "../game.module.css";
import { modeLabels } from "./[templateId]/connection-settings";
import { closeReason, duration, nodeName, timeLeft, type RoomPlan, type RoomRecord, type RoomTemplate } from "./room-state";

type Log = { template: string; failed: boolean; message: string; at: string };

const refreshMs = 2000;

const problems: Record<string, string> = {
  name_taken: "A template has this name already.",
  invalid_name: "Names use letters, digits and _ - . : only.",
  invalid_tick_rate: "Pick one of the tick rates.",
  tick_rate_over_plan: "Your plan doesn't allow this tick rate.",
  too_many_templates: "A game can have 50 templates.",
  template_not_published: "Publish this template first.",
  too_many_rooms: "Your plan can't keep more rooms open at once.",
  invalid_lifetime: "A room lives from 10 seconds to a day.",
  invalid_data: "The data isn't valid JSON or is over 12 KB.",
  region_not_allowed: "Pick this region in the settings of the game first.",
  region_unavailable: "No server of that region answers right now.",
};

export function RoomList({ gameId }: { gameId: string }) {
  const router = useRouter();
  const creating = useRef<HTMLDialogElement>(null);
  const opening = useRef<HTMLDialogElement>(null);
  const [templates, setTemplates] = useState<RoomTemplate[] | null>(null);
  const [open, setOpen] = useState<RoomRecord[]>([]);
  const [recent, setRecent] = useState<RoomRecord[]>([]);
  const [logs, setLogs] = useState<Log[]>([]);
  const [plan, setPlan] = useState<RoomPlan | null>(null);
  const [rates, setRates] = useState<number[]>([]);
  const [regions, setRegions] = useState<string[]>([]);
  const [region, setRegion] = useState("");
  const [now, setNow] = useState(() => Date.now());
  const [onlyErrors, setOnlyErrors] = useState(false);
  const [failed, setFailed] = useState(false);
  const [name, setName] = useState("");
  const [rate, setRate] = useState(8);
  const [chosen, setChosen] = useState("");
  const [lifetime, setLifetime] = useState("");
  const [data, setData] = useState("");
  const [closing, setClosing] = useState<RoomRecord | null>(null);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [message, setMessage] = useState<string | null>(null);

  const shownLogs = onlyErrors ? logs.filter((line) => line.failed) : logs;
  const published = templates?.filter((item) => item.liveVersion !== null) ?? [];

  const load = useCallback(
    async (signal?: AbortSignal) => {
      const response = await fetch(`/api/game/rooms?${new URLSearchParams({ id: gameId })}`, { signal });

      if (!response.ok) {
        throw new Error(`Loading failed with ${response.status}`);
      }

      const body = (await response.json()) as { templates: RoomTemplate[]; open: RoomRecord[]; recent: RoomRecord[]; logs: Log[]; plan: RoomPlan; tickRates: number[]; regions: string[] };

      setTemplates(body.templates);
      setOpen(body.open);
      setRecent(body.recent);
      setLogs(body.logs);
      setPlan(body.plan);
      setRates(body.tickRates);
      setRegions(body.regions);
      setNow(Date.now());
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

  async function post(path: string, body: object) {
    const response = await fetch(`/api/game/rooms/${path}`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ gameId, ...body }),
    });

    return { response, answer: (await response.json().catch(() => null)) as { id?: string; error?: string } | null };
  }

  async function create(event: FormEvent) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    try {
      const { response, answer } = await post("templates/create", { name: name.trim(), tickRate: rate, source: roomStarter });

      if (response.ok && answer?.id) {
        // The page stays alive behind the next one, an open modal would keep blocking it
        creating.current?.close();
        setName("");
        setPending(false);
        router.push(`/dashboard/games/${gameId}/rooms/${answer.id}`);
        return;
      }

      setProblem(problems[answer?.error ?? ""] ?? "Couldn't do that. Try again.");
    } catch {
      setProblem("Couldn't do that. Try again.");
    }

    setPending(false);
  }

  function startOpening(template?: string) {
    setChosen(template ?? published[0]?.name ?? "");
    setRegion(regions[0] ?? "");
    setLifetime("");
    setData("");
    setProblem(null);
    opening.current?.showModal();
  }

  async function openRoom(event: FormEvent) {
    event.preventDefault();
    setProblem(null);

    let parsed: unknown = undefined;

    if (data.trim()) {
      try {
        parsed = JSON.parse(data);
      } catch {
        setProblem(problems.invalid_data);
        return;
      }
    }

    setPending(true);

    try {
      const minutes = Number(lifetime);
      const { response, answer } = await post("open", { template: chosen, region, lifetime: lifetime ? Math.round(minutes * 60) : null, ...(parsed === undefined ? {} : { data: parsed }) });

      if (response.ok) {
        opening.current?.close();
        setMessage(null);
        await load();
      } else {
        setProblem(problems[answer?.error ?? ""] ?? "Couldn't do that. Try again.");
      }
    } catch {
      setProblem("Couldn't do that. Try again.");
    }

    setPending(false);
  }

  async function closeRoom(room: RoomRecord) {
    setClosing(null);

    const { response } = await post("close", { roomId: room.id });

    setMessage(response.ok ? null : "That room has closed already.");
    await load().catch(() => setFailed(true));
  }

  return (
    <>
      {plan && (
        <p className={styles.hint}>
          Your plan keeps {plan.maxRooms.toLocaleString("en-US")} rooms open at once, up to {plan.maxTickRate} ticks a second. A room is paid like a loop, by its memory, its code time and its ticks.
        </p>
      )}

      {failed && <p className={styles.error}>Couldn&apos;t load the rooms. Try again.</p>}
      {message && <p className={styles.error}>{message}</p>}

      <section className={styles.card}>
        <div className={styles.cardHead}>
          <h2>Open rooms</h2>
          <button className={styles.addRule} type="button" disabled={published.length === 0} onClick={() => startOpening()}>
            + Open a room
          </button>
        </div>

        {open.length === 0 ? (
          <p className={styles.hint}>{published.length === 0 ? "Publish a template, then open rooms here, from Luau with anteiku.rooms.create or let players join them." : "No room is open now. Luau opens them with anteiku.rooms.create, or open one here."}</p>
        ) : (
          <ul className={styles.roomList} aria-label="Open rooms">
            {open.map((room) => (
              <li key={room.id} className={styles.roomRow}>
                <span className={styles.roomMark} style={{ background: toneOf(room.template) }} aria-hidden="true">
                  {room.template[0]?.toUpperCase()}
                </span>
                <span className={styles.userMain}>
                  <b>{room.template}</b>
                  <small>
                    <code>{room.id.slice(0, 8)}</code> · opened {timeAgo(room.createdAt)}
                  </small>
                </span>
                <span className={styles.userSeen}>
                  {room.region || "—"}
                  <small>{nodeName(room.node)}</small>
                </span>
                <span className={styles.userSeen}>
                  {room.players} {room.players === 1 ? "player" : "players"}
                  <small>{room.tickRate} ticks a second</small>
                </span>
                <span className={styles.userSeen}>
                  {timeLeft(room.closesAt, now)}
                  <small>left</small>
                </span>
                <button className={styles.quietButton} type="button" onClick={() => setClosing(room)}>
                  Close
                </button>
              </li>
            ))}
          </ul>
        )}
      </section>

      <div className={styles.cardHead}>
        <h2 className={styles.sectionTitle}>Templates</h2>
      </div>

      {templates?.length === 0 && (
        <section className={styles.card}>
          <div className={styles.cardHead}>
            <h2>No templates yet</h2>
            <button className={styles.addRule} type="button" onClick={() => creating.current?.showModal()}>
              + New template
            </button>
          </div>
          <p className={styles.hint}>A template has the code of a room, how fast it ticks, how many players fit in it and when it closes.</p>
        </section>
      )}

      {templates && templates.length > 0 && (
        <ul className={styles.pluginGrid} aria-label="Templates">
          {templates.map((item) => {
            const count = open.filter((room) => room.template === item.name).length;

            return (
              <li key={item.id}>
                <div className={styles.pluginCard}>
                  <Link className={styles.pluginTop} href={`/dashboard/games/${gameId}/rooms/${item.id}`} data-iris="off">
                    <span className={styles.pluginMark} style={{ background: toneOf(item.name) }} aria-hidden="true">
                      {item.name[0]?.toUpperCase()}
                    </span>
                    <b>{item.name}</b>
                    <span className={`${styles.loopState} ${count > 0 ? styles.loopOn : ""}`}>
                      <i aria-hidden="true" />
                      {item.liveVersion === null ? "Draft" : count > 0 ? `${count} open` : "Ready"}
                    </span>
                  </Link>

                  <dl className={styles.loopStats}>
                    <div>
                      <dt>Ticks</dt>
                      <dd>{item.tickRate}/s</dd>
                    </div>
                    <div>
                      <dt>Players</dt>
                      <dd>{item.maxPlayers}</dd>
                    </div>
                    <div>
                      <dt>Lives</dt>
                      <dd>{duration(item.lifetime)}</dd>
                    </div>
                  </dl>

                  <div className={styles.loopFoot}>
                    <small>
                      {modeLabels[item.connection.mode]} · {item.emptyClose === null ? "stays open" : `closes after ${duration(item.emptyClose)} empty`}
                    </small>

                    {item.liveVersion !== null && (
                      <button className={styles.quietButton} type="button" onClick={() => startOpening(item.name)}>
                        Open
                      </button>
                    )}
                  </div>
                </div>
              </li>
            );
          })}

          <li>
            <button className={`${styles.pluginCard} ${styles.pluginNew}`} type="button" onClick={() => creating.current?.showModal()}>
              + New template
            </button>
          </li>
        </ul>
      )}

      {recent.length > 0 && (
        <section className={styles.card}>
          <h2>Closed lately</h2>

          <ul className={styles.roomList} aria-label="Closed rooms">
            {recent.map((room) => (
              <li key={room.id} className={`${styles.roomRow} ${styles.roomClosed}`}>
                <span className={styles.roomMark} style={{ background: toneOf(room.template) }} aria-hidden="true">
                  {room.template[0]?.toUpperCase()}
                </span>
                <span className={styles.userMain}>
                  <b>{room.template}</b>
                  <small>
                    <code>{room.id.slice(0, 8)}</code> · {room.closedAt ? `closed ${timeAgo(room.closedAt)}` : ""}
                  </small>
                </span>
                <span className={styles.userSeen}>
                  {room.region || "—"}
                  <small>{nodeName(room.node)}</small>
                </span>
                <span className={`${styles.userSeen} ${styles.roomReason}`}>{closeReason(room.closeReason)}</span>
              </li>
            ))}
          </ul>
        </section>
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
          <p className={styles.logEmpty}>{onlyErrors ? "No errors, nice." : "Opens, closes, errors and anteiku.log lines of rooms show up here."}</p>
        ) : (
          <ul className={styles.logList}>
            {shownLogs.map((line, index) => (
              <li key={index} className={line.failed ? styles.logFailed : ""}>
                <time dateTime={line.at}>{new Date(line.at).toLocaleTimeString("en-US", { timeStyle: "short" })}</time>
                <span>{line.template}</span>
                <code>{line.message}</code>
              </li>
            ))}
          </ul>
        )}
      </section>

      {closing && (
        <ConfirmDialog
          title="Close this room?"
          subject={`${closing.template} · ${closing.id.slice(0, 8)}`}
          text="Its players are sent out and its stop function runs. What it kept in memory is gone."
          action="Close"
          onClose={() => setClosing(null)}
          onConfirm={() => void closeRoom(closing)}
        />
      )}

      <dialog ref={creating} className={styles.smallModal} aria-label="New template">
        <h3>New template</h3>

        <form onSubmit={create}>
          <input aria-label="Name" placeholder="arena" maxLength={64} spellCheck={false} required value={name} onChange={(event) => setName(event.target.value)} />

          <div className={styles.rateChips} role="group" aria-label="Ticks a second">
            {rates.map((item) => (
              <button key={item} type="button" aria-pressed={item === rate} disabled={item > (plan?.maxTickRate ?? 128)} onClick={() => setRate(item)}>
                {item}
              </button>
            ))}
          </div>

          {problem && <p className={styles.error}>{problem}</p>}

          <div className={styles.modalActions}>
            <button className={styles.quietButton} type="button" disabled={pending} onClick={() => creating.current?.close()}>
              Cancel
            </button>
            <button className="button" type="submit" disabled={pending}>
              {pending ? "Creating..." : "Create"}
            </button>
          </div>
        </form>
      </dialog>

      <dialog ref={opening} className={styles.smallModal} aria-label="Open a room">
        <h3>Open a room</h3>

        <form onSubmit={openRoom}>
          <select aria-label="Template" value={chosen} onChange={(event) => setChosen(event.target.value)}>
            {published.map((item) => (
              <option key={item.id} value={item.name}>
                {item.name}
              </option>
            ))}
          </select>
          {regions.length > 1 && (
            <select aria-label="Region" value={region} onChange={(event) => setRegion(event.target.value)}>
              {regions.map((item) => (
                <option key={item} value={item}>
                  {item || "This server"}
                </option>
              ))}
            </select>
          )}
          <input
            aria-label="Lifetime in minutes"
            type="number"
            min={1}
            max={1440}
            step="any"
            placeholder={`Lifetime in minutes, ${Math.round((published.find((item) => item.name === chosen)?.lifetime ?? 3600) / 60)} from the template`}
            value={lifetime}
            onChange={(event) => setLifetime(event.target.value)}
          />
          <textarea aria-label="Data" rows={3} spellCheck={false} placeholder='Data as JSON, the room reads it as anteiku.room.data: { "map": "docks" }' value={data} onChange={(event) => setData(event.target.value)} />

          {problem && <p className={styles.error}>{problem}</p>}

          <div className={styles.modalActions}>
            <button className={styles.quietButton} type="button" disabled={pending} onClick={() => opening.current?.close()}>
              Cancel
            </button>
            <button className="button" type="submit" disabled={pending || !chosen}>
              {pending ? "Opening..." : "Open"}
            </button>
          </div>
        </form>
      </dialog>
    </>
  );
}
