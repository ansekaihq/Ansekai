"use client";

import Link from "next/link";
import { useState } from "react";

import { centsOf, centsText, type Overage } from "@/lib/billing";

import styles from "../game.module.css";

// How far above the credit of the plan this game may go in a month, inside the limit of the account
export function OverageLimit({ gameId, initial }: { gameId: string; initial: Overage }) {
  const [overage, setOverage] = useState(initial);
  const game = overage.games.find((item) => item.id === gameId);
  const [text, setText] = useState(String((game?.limit ?? 0) / 100));
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  if (!game) {
    return null;
  }

  const left = Math.max(overage.limit - (overage.gamesLimit - game.limit), 0);

  async function save(event: React.FormEvent) {
    event.preventDefault();

    const cents = centsOf(text);

    if (cents === null) {
      setMessage({ text: "Type an amount in dollars.", problem: true });
      return;
    }

    setPending(true);
    setMessage(null);

    try {
      const response = await fetch("/api/billing/game-limit", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ gameId, cents }) });
      const body = (await response.json().catch(() => ({}))) as { overage?: Overage; error?: string; left?: number };

      if (response.ok && body.overage) {
        setOverage(body.overage);
        setMessage({ text: "Saved.", problem: false });
      } else if (body.error === "limit_above_account") {
        setMessage({ text: `The account leaves ${centsText(body.left ?? 0)} for this game. Raise the limit of the account on the Plan page first.`, problem: true });
      } else {
        setMessage({ text: "Couldn't save that. Try again.", problem: true });
      }
    } catch {
      setMessage({ text: "Can't reach the server. Check your connection.", problem: true });
    }

    setPending(false);
  }

  return (
    <section className={styles.card}>
      <h2>Overage limit</h2>
      <p className={styles.hint}>
        Your plan includes {centsText(overage.credit)} of use a month for all games. Above it this game may use up to this amount, its share of the overage counts by its part of
        the use. At the limit what costs waits until next month: plugins, loops, rooms, the Realtime Database, the cache and file downloads. Sign in and Player Data go on.
      </p>

      <form className={styles.overageForm} onSubmit={(event) => void save(event)}>
        <label htmlFor="game-limit">Limit in dollars</label>
        <input id="game-limit" inputMode="decimal" value={text} onChange={(event) => setText(event.target.value)} />
        <button type="submit" className="button" disabled={pending}>
          {pending ? "Saving..." : "Save"}
        </button>
      </form>

      <p className={message?.problem ? styles.error : styles.hint} role={message?.problem ? "alert" : "status"}>
        {message?.text ??
          (overage.chargeable ? (
            <>
              The account allows {centsText(overage.limit)}, {centsText(left)} of it is left for this game. <Link href="/dashboard/plans">Change the account limit</Link>
            </>
          ) : (
            <>
              Overage needs a paid subscription, until then the game stops at the credit of the plan. <Link href="/dashboard/plans">See the plans</Link>
            </>
          ))}
      </p>
    </section>
  );
}
