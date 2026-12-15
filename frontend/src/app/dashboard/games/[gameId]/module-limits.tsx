"use client";

import { useState } from "react";

import { Select } from "@/components/ui/select";
import type { ModuleLimits, RateRule } from "@/lib/auth";

import styles from "./game.module.css";

type ModuleLimitsEditorProps = {
  gameId: string;
  module: string;
  limits: ModuleLimits;
  view: "rate" | "access" | null;
  onSaved: () => void;
};

const maxRules = 10;
const defaultRule: RateRule = { scope: "ip", windowSeconds: 60, maxRequests: 100, blockSeconds: 300 };

function toLines(networks: string[]) {
  return networks.join("\n");
}

function fromLines(text: string) {
  return text
    .split(/[\n,]/)
    .map((line) => line.trim())
    .filter(Boolean);
}

// Both tabs stay mounted and share one save, so a switch never loses what was typed
export function ModuleLimitsEditor({ gameId, module, limits, view, onSaved }: ModuleLimitsEditorProps) {
  const [rules, setRules] = useState(limits.rules);
  const [allow, setAllow] = useState(toLines(limits.allow));
  const [block, setBlock] = useState(toLines(limits.block));
  const [pending, setPending] = useState(false);
  const [status, setStatus] = useState<"saved" | "invalid" | "failed" | null>(null);

  function change(index: number, part: Partial<RateRule>) {
    setRules(rules.map((rule, position) => (position === index ? { ...rule, ...part } : rule)));
    setStatus(null);
  }

  async function save() {
    setPending(true);
    setStatus(null);

    try {
      const response = await fetch("/api/game/limits", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, module, limits: { rules, allow: fromLines(allow), block: fromLines(block) } }),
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
      <div className={`${styles.tabPanel} ${styles.tabPanelSaved}`} role="tabpanel" aria-label="Rate limit" hidden={view !== "rate"}>
        <p className={styles.hint}>Stops a client that sends too much. Block for 0 seconds only refuses until the count drops.</p>

        {rules.length > 0 && (
          <ul className={styles.rules}>
            {rules.map((rule, index) => (
              <li key={index}>
                <Select
                  small
                  label="Who is counted"
                  value={rule.scope}
                  options={[
                    { value: "ip", label: "Same IP" },
                    { value: "any", label: "All IPs together" },
                  ]}
                  onChange={(scope) => change(index, { scope: scope as RateRule["scope"] })}
                />

                <input aria-label="Requests" type="number" min={1} value={rule.maxRequests} onChange={(event) => change(index, { maxRequests: event.target.valueAsNumber })} />
                <span>requests in</span>
                <input aria-label="Window in seconds" type="number" min={1} value={rule.windowSeconds} onChange={(event) => change(index, { windowSeconds: event.target.valueAsNumber })} />
                <span>sec, block for</span>
                <input aria-label="Block in seconds" type="number" min={0} value={rule.blockSeconds} onChange={(event) => change(index, { blockSeconds: event.target.valueAsNumber })} />
                <span>sec</span>

                <button className={styles.ruleRemove} type="button" aria-label="Remove rule" onClick={() => setRules(rules.filter((_, position) => position !== index))}>
                  ×
                </button>
              </li>
            ))}
          </ul>
        )}

        {rules.length < maxRules && (
          <button className={styles.addRule} type="button" onClick={() => setRules([...rules, defaultRule])}>
            + Add rule
          </button>
        )}

      </div>

      <div className={`${styles.tabPanel} ${styles.tabPanelSaved} ${styles.accessPanel}`} role="tabpanel" aria-label="Access" hidden={view !== "access"}>
        <p className={styles.hint}>One address or range on each line, like 203.0.113.7 or 10.0.0.0/8.</p>

        <div className={styles.lists}>
          <label>
            Only these can connect
            <textarea rows={3} value={allow} placeholder="Everyone can connect" spellCheck={false} onChange={(event) => setAllow(event.target.value)} />
          </label>

          <label>
            Never these
            <textarea rows={3} value={block} placeholder="Nobody is blocked" spellCheck={false} onChange={(event) => setBlock(event.target.value)} />
          </label>
      </div>

      </div>

      <div className={styles.saveRow} hidden={view === null}>
        <button className="button" type="button" disabled={pending} onClick={save}>
          {pending ? "Saving..." : "Save limits"}
        </button>

        <span role="status">
          {status === "saved" && <span className={styles.ok}>Saved.</span>}
          {status === "invalid" && <span className={styles.error}>Check the numbers and the addresses.</span>}
          {status === "failed" && <span className={styles.error}>Couldn&apos;t save that. Try again.</span>}
        </span>
      </div>
    </>
  );
}
