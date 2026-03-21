"use client";

import { useState } from "react";

import type { DataAccess, DataSettings } from "@/lib/auth";
import { dataAccess } from "@/lib/modules";

import styles from "../game.module.css";

type DataRulesProps = {
  gameId: string;
  settings: DataSettings;
  onSaved: () => void;
};

type KeyRule = { key: string; access: DataAccess };

const maxRules = 200;

export function DataRules({ gameId, settings, onSaved }: DataRulesProps) {
  const [fallback, setFallback] = useState<DataAccess>(settings.defaultAccess ?? "private");
  const [rules, setRules] = useState<KeyRule[]>(Object.entries(settings.keys ?? {}).map(([key, access]) => ({ key, access })));
  const [pending, setPending] = useState(false);
  const [status, setStatus] = useState<"saved" | "invalid" | "failed" | null>(null);

  function change(index: number, part: Partial<KeyRule>) {
    setRules(rules.map((rule, position) => (position === index ? { ...rule, ...part } : rule)));
    setStatus(null);
  }

  async function save() {
    setPending(true);
    setStatus(null);

    try {
      const response = await fetch("/api/game/data/rules", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, defaultAccess: fallback, keys: Object.fromEntries(rules.map((rule) => [rule.key.trim(), rule.access])) }),
      });

      if (response.ok) {
        setStatus("saved");
        onSaved();
      } else {
        setStatus(response.status === 400 ? "invalid" : "failed");
      }
    } catch {
      setStatus("failed");
    }

    setPending(false);
  }

  return (
    <>
      <p className={styles.hint}>Who reaches a key from a game client. Keys are free, a key without a rule follows the default. The panel and server side code reach everything.</p>

      <h4 className={styles.subgroup}>Default</h4>

      <div className={styles.deliveries} role="radiogroup" aria-label="Default access">
        {dataAccess.map((item) => (
          <button
            key={item.id}
            type="button"
            role="radio"
            aria-checked={item.id === fallback}
            onClick={() => {
              setFallback(item.id);
              setStatus(null);
            }}
          >
            <b>{item.label}</b>
            <small>{item.text}</small>
          </button>
        ))}
      </div>

      <h4 className={styles.subgroup}>Rules for single keys</h4>

      {rules.length > 0 && (
        <ul className={styles.rules}>
          {rules.map((rule, index) => (
            <li key={index} className={styles.keyRule}>
              <input aria-label="Key" placeholder="gold" maxLength={128} spellCheck={false} value={rule.key} onChange={(event) => change(index, { key: event.target.value })} />

              <select aria-label="Access" value={rule.access} onChange={(event) => change(index, { access: event.target.value as DataAccess })}>
                {dataAccess.map((item) => (
                  <option key={item.id} value={item.id}>
                    {item.label}
                  </option>
                ))}
              </select>

              <button
                className={styles.ruleRemove}
                type="button"
                aria-label="Remove rule"
                onClick={() => {
                  setRules(rules.filter((_, position) => position !== index));
                  setStatus(null);
                }}
              >
                ×
              </button>
            </li>
          ))}
        </ul>
      )}

      {rules.length < maxRules && (
        <button className={styles.addRule} type="button" onClick={() => setRules([...rules, { key: "", access: "server" }])}>
          + Add rule
        </button>
      )}

      <div className={styles.tokenSave}>
        <button className="button" type="button" disabled={pending} onClick={save}>
          {pending ? "Saving..." : "Save keys"}
        </button>

        <span role="status">
          {status === "saved" && <span className={styles.ok}>Saved.</span>}
          {status === "invalid" && <span className={styles.error}>Keys use letters, digits and _ - . : only.</span>}
          {status === "failed" && <span className={styles.error}>Couldn&apos;t save that. Try again.</span>}
        </span>
      </div>
    </>
  );
}
