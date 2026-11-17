"use client";

import { useState } from "react";

import type { ModuleConfig } from "@/lib/auth";
import { timeAgo } from "@/lib/format";
import { modes } from "@/lib/modules";

import styles from "./game.module.css";

type ExclusiveSwitchProps = {
  gameId: string;
  module: string;
  config: ModuleConfig;
  webSdk: boolean;
  onSaved: (change: Partial<ModuleConfig>) => void;
};

const units = [
  { id: "hours", label: "hours", seconds: 3600 },
  { id: "days", label: "days", seconds: 86400 },
];

const maxSeconds = 30 * 86400;

function fullDate(date: string) {
  return new Date(date).toLocaleString("en-US", { dateStyle: "medium", timeStyle: "short" });
}

// Turning a module strict at once would fail the next call of everyone who is online, so it can wait for them
export function ExclusiveSwitch({ gameId, module, config, webSdk, onSaved }: ExclusiveSwitchProps) {
  const [choosing, setChoosing] = useState(false);
  const [amount, setAmount] = useState(1);
  const [unit, setUnit] = useState("hours");
  const [pending, setPending] = useState(false);
  const [failed, setFailed] = useState(false);

  const name = modes.find((item) => item.id === config.mode)?.label ?? config.mode;
  const waiting = !config.exclusive && config.exclusiveFrom !== null;
  const seconds = Math.round(amount * (units.find((item) => item.id === unit)?.seconds ?? 3600));
  const tooLong = !(seconds > 0 && seconds <= maxSeconds);

  async function send(on: boolean, delay = 0) {
    setPending(true);
    setFailed(false);

    try {
      const response = await fetch("/api/game/module", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({
          gameId,
          module,
          mode: config.mode,
          delivery: config.delivery,
          encryption: config.encryption,
          keyExchange: config.keyExchange,
          sdkAccess: config.sdkAccess,
          exclusive: on,
          exclusiveIn: on ? delay : undefined,
        }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      onSaved({ exclusive: on && delay === 0, exclusiveFrom: on ? new Date(Date.now() + delay * 1000).toISOString() : null });
      setChoosing(false);
    } catch {
      setFailed(true);
    }

    setPending(false);
  }

  let text = "Off: a client that arrives another way still gets an answer and is told to move here.";

  // What browsers take for TCP or UDP keeps answering, a browser has nothing else
  const browsers = (config.mode === "tcp" || config.mode === "udp") && (config.browser ?? []).length > 0
    ? ` ${(config.browser ?? []).map((mode) => (mode === "webtransport" ? "WebTransport" : "WebSocket")).join(" and ")} stay open for browsers.`
    : "";

  // Files follow a WebSocket or WebTransport, on TCP and UDP their bytes stay on HTTPS, which the lock never closes for them
  const bytes = module === "storage" && (config.mode === "tcp" || config.mode === "udp") ? " The bytes of files still go over HTTPS." : "";

  if (config.exclusive) {
    text = (config.mode !== "http" && webSdk ? `On: only ${name} answers, and HTTP too because the Web SDK is on. Turn the Web SDK off on the SDK page to close HTTP.` : `On: only ${name} answers, every other connection is refused.`) + browsers + bytes;
  } else if (waiting && config.exclusiveFrom) {
    text = `Turns on ${fullDate(config.exclusiveFrom)}, ${timeAgo(config.exclusiveFrom).toLowerCase()}. Until then every connection answers and tells clients to move to ${name}.`;
  }

  return (
    <div className={`${styles.row} ${styles.rowAfter} ${styles.exclusive}`}>
      <span>
        <b>Only this connection</b>
        <small>{text}</small>
      </span>

      <button
        className={styles.toggle}
        type="button"
        role="switch"
        aria-checked={config.exclusive || waiting}
        aria-label="Only this connection"
        disabled={pending}
        onClick={() => (config.exclusive || waiting ? void send(false) : setChoosing(!choosing))}
      >
        <i />
      </button>

      {(choosing || waiting) && (
        <div className={styles.exclusiveMore}>
          {choosing && (
            <div className={styles.exclusiveWhen}>
              <button className="button" type="button" disabled={pending} onClick={() => void send(true)}>
                Turn on now
              </button>

              <span>or in</span>
              <input aria-label="How long to wait" type="number" min={1} value={amount} onChange={(event) => setAmount(event.target.valueAsNumber)} />
              <select aria-label="Unit" value={unit} onChange={(event) => setUnit(event.target.value)}>
                {units.map((item) => (
                  <option key={item.id} value={item.id}>
                    {item.label}
                  </option>
                ))}
              </select>
              <button className={styles.quietButton} type="button" disabled={pending || tooLong} onClick={() => void send(true, seconds)}>
                Turn on later
              </button>
            </div>
          )}

          {waiting && !choosing && (
            <div className={styles.exclusiveWhen}>
              <button className={styles.quietButton} type="button" disabled={pending} onClick={() => void send(true)}>
                Turn on now
              </button>
            </div>
          )}

          {tooLong && choosing && <p className={styles.error}>Wait 30 days at most.</p>}
        </div>
      )}

      <p className={styles.exclusiveNote}>
        There is no fallback{config.mode === "tcp" || config.mode === "udp" ? ", except what browsers take for it" : ""}. A player who is online on another connection fails one call: the answer names {name} and the next call goes there. The Ansekai SDKs send that call again by
        themselves, a client of your own has to read the protocol in the answer. Waiting a few hours gives online players time to move first.
      </p>

      {failed && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
    </div>
  );
}
