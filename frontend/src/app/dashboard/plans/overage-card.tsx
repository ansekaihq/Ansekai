"use client";

import Link from "next/link";
import { useState } from "react";

import { centsOf, centsText, type Overage } from "@/lib/billing";

import styles from "./plans.module.css";

const problems: Record<string, string> = {
  limit_below_games: "Your games allow more than that together, lower their limits in their settings first.",
  invalid_limit: "Type an amount in dollars, up to $100,000.",
};

// What the plan pays for this month and how far above it the account may go, every game has its own limit inside this one
export function OverageCard({ initial }: { initial: Overage }) {
  const [overage, setOverage] = useState(initial);
  const [text, setText] = useState(String(initial.limit / 100));
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  async function save(event: React.FormEvent) {
    event.preventDefault();

    const cents = centsOf(text);

    if (cents === null) {
      setMessage({ text: problems.invalid_limit, problem: true });
      return;
    }

    setPending(true);
    setMessage(null);

    try {
      const response = await fetch("/api/billing/limit", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ cents }) });
      const body = (await response.json().catch(() => ({}))) as { overage?: Overage; error?: string };

      if (response.ok && body.overage) {
        setOverage(body.overage);
        setMessage({ text: "Saved.", problem: false });
      } else {
        setMessage({ text: problems[body.error ?? ""] ?? "Couldn't save that. Try again.", problem: true });
      }
    } catch {
      setMessage({ text: "Can't reach the server. Check your connection.", problem: true });
    }

    setPending(false);
  }

  const share = overage.credit > 0 ? Math.min(overage.used / overage.credit, 1) : 1;

  return (
    <section className={styles.subscription} aria-label="Use this month">
      <div>
        <h2 className={styles.overageTitle}>Use this month</h2>
        <p className={styles.fine}>
          {centsText(overage.used)} of the {centsText(overage.credit)} your plan includes
          {overage.overage > 0 ? `, ${centsText(overage.overage)} above it` : ""}.
        </p>
        <div className={styles.meter} role="meter" aria-valuemin={0} aria-valuemax={overage.credit} aria-valuenow={Math.min(overage.used, overage.credit)} aria-label="Included use">
          <span style={{ width: `${share * 100}%` }} />
        </div>
      </div>

      {overage.reached && (
        <p className={styles.warning} role="alert">
          The overage limit is reached. Plugins, loops, rooms, the Realtime Database, the cache and file downloads wait until next month or until you raise a limit. Sign in and Player Data go on.
        </p>
      )}

      <form className={styles.limitForm} onSubmit={(event) => void save(event)}>
        <label htmlFor="account-limit">
          <b>Overage limit of the account</b>
          <span className={styles.fine}>The most use above the plan you pay for in a month, for all games together. $0 turns overage off.</span>
        </label>
        <div className={styles.limitRow}>
          <span className={styles.dollar}>$</span>
          <input id="account-limit" inputMode="decimal" value={text} onChange={(event) => setText(event.target.value)} aria-describedby="account-limit-note" />
          <button type="submit" className={styles.quiet} disabled={pending}>
            {pending ? "Saving..." : "Save"}
          </button>
        </div>
        <p id="account-limit-note" className={message?.problem ? styles.error : styles.fine} role={message?.problem ? "alert" : "status"}>
          {message?.text ??
            (overage.chargeable
              ? `Use above the plan is charged every week once it passes $1, and before a cancel. Your games allow ${centsText(overage.gamesLimit)} together.`
              : "Overage needs a paid subscription, during a trial or without one the limits allow nothing and games stop at the credit of the plan.")}
        </p>
      </form>

      {overage.games.length > 0 && (
        <div className={styles.charges}>
          <h3>Limits of the games</h3>
          <ul>
            {overage.games.map((game) => (
              <li key={game.id}>
                <span>{game.name}</span>
                <b>{centsText(game.limit)}</b>
                <small>
                  <Link href={`/dashboard/games/${game.id}/settings`}>Change in its settings</Link>
                </small>
              </li>
            ))}
          </ul>
        </div>
      )}
    </section>
  );
}
