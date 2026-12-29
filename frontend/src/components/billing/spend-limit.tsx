"use client";

import Link from "next/link";
import { useState } from "react";

import { centsOf, centsText, type Overage } from "@/lib/billing";

import styles from "./spend-limit.module.css";

const kAccountSteps = [0, 1000, 2500, 5000, 10000];
const kGameSteps = [0, 500, 1000, 2500];

const problems: Record<string, string> = {
  limit_below_games: "Your games allow more than that together, lower their limits first.",
  invalid_limit: "Type an amount in dollars, up to $100,000.",
  rate_limited: "That was tried a few times already, wait an hour.",
  not_subscribed: "No subscription runs that takes the charge, pick a plan first.",
};

// How far above the credit of the plan the account, or one game inside it, may go in a month
// The account limit holds every game, a game takes its share of what the account leaves
export function SpendLimit({ initial, gameId }: { initial: Overage; gameId?: string }) {
  const [overage, setOverage] = useState(initial);
  const game = gameId ? overage.games.find((item) => item.id === gameId) : undefined;
  const current = game ? game.limit : overage.limit;
  const [text, setText] = useState(String(current / 100));
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  if (gameId && !game) {
    return null;
  }

  // What the other games already hold of the account, a game can't go past the rest
  const left = game ? Math.max(overage.limit - (overage.gamesLimit - game.limit), 0) : overage.limit;
  const steps = (game ? kGameSteps : kAccountSteps).filter((cents) => !game || cents <= left);
  const typed = centsOf(text);
  const state = overage.byBalance ? (overage.reached ? "reached" : "balance") : !overage.chargeable ? "locked" : overage.reached ? "reached" : current === 0 ? "off" : "on";
  const stateText = { balance: "From your balance", locked: "Needs a subscription", reached: "Limit reached", off: "Off", on: "On" }[state];

  async function save(cents: number | null) {
    if (cents === null) {
      setMessage({ text: problems.invalid_limit, problem: true });
      return;
    }

    setText(String(cents / 100));
    setPending(true);
    setMessage(null);

    try {
      const response = await fetch(game ? "/api/billing/game-limit" : "/api/billing/limit", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(game ? { gameId, cents } : { cents }),
      });
      const body = (await response.json().catch(() => ({}))) as { overage?: Overage; error?: string; left?: number };

      if (response.ok && body.overage) {
        setOverage(body.overage);
        setMessage({ text: "Saved.", problem: false });
      } else if (body.error === "limit_above_account") {
        setMessage({ text: `The account leaves ${centsText(body.left ?? 0)} for this game, raise the account limit first.`, problem: true });
      } else {
        setMessage({ text: problems[body.error ?? ""] ?? "Couldn't save that. Try again.", problem: true });
      }
    } catch {
      setMessage({ text: "Can't reach the server. Check your connection.", problem: true });
    }

    setPending(false);
  }

  // The card works again: what it refused is charged once more
  async function retry() {
    setPending(true);
    setMessage(null);

    try {
      const response = await fetch("/api/billing/retry", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" });
      const body = (await response.json().catch(() => ({}))) as { overage?: Overage; error?: string };

      if (response.ok && body.overage) {
        setOverage(body.overage);
        const { unpaid, takenBack, asking } = body.overage;

        if (asking) {
          setMessage({ text: "Paddle didn't answer yet. We look again in ten minutes, you don't need to do anything.", problem: false });
        } else if (unpaid > takenBack) {
          setMessage({ text: "The card refused it again.", problem: true });
        } else {
          setMessage({ text: takenBack > 0 ? "Paid, only the payment your bank took back is open now." : "Paid, use above the plan goes on.", problem: false });
        }
      } else {
        setMessage({ text: problems[body.error ?? ""] ?? "Couldn't try that. Try again.", problem: true });
      }
    } catch {
      setMessage({ text: "Can't reach the server. Check your connection.", problem: true });
    }

    setPending(false);
  }

  // The bar runs from nothing to the credit and on to the limit, what was used fills it
  const scale = Math.max(overage.credit + overage.limit, overage.used, 1);
  const included = Math.min(overage.used, overage.credit);
  const above = Math.max(overage.used - overage.credit, 0);

  return (
    <section className={styles.card} aria-label="Spending limit">
      <header className={styles.head}>
        <div>
          <h2>Spending limit</h2>
          <p>{game ? "The most this game may use above the plan in a month." : "The most your account may use above the plan in a month, all games together."}</p>
        </div>
        <span className={styles.state} data-state={state}>
          {stateText}
        </span>
      </header>

      {!game && (
        <div className={styles.usage}>
          <div className={styles.numbers}>
            <span>
              <b>{centsText(overage.used)}</b> used this month
            </span>
            <span>
              {centsText(overage.credit)} included{overage.limit > 0 && ` · up to ${centsText(overage.credit + overage.limit)}`}
            </span>
          </div>

          <div className={styles.bar} role="meter" aria-label="Use this month" aria-valuemin={0} aria-valuemax={overage.credit + overage.limit} aria-valuenow={overage.used}>
            <span className={styles.included} style={{ width: `${(included / scale) * 100}%` }} />
            <span className={styles.above} style={{ width: `${(above / scale) * 100}%` }} />
            <i className={styles.credit} style={{ left: `${(overage.credit / scale) * 100}%` }} aria-hidden="true" />
          </div>

          <div className={styles.legend} aria-hidden="true">
            <span>
              <i className={styles.dotIncluded} /> Included
            </span>
            <span>
              <i className={styles.dotAbove} /> Above the plan
            </span>
          </div>
        </div>
      )}

      {!overage.byBalance && overage.takenBack > 0 && (
        <p className={styles.notice} role="alert">
          {centsText(overage.takenBack)} went back to you through your bank, so games stop at what the plan includes until the bank gives it back. Write to us if that was a mistake.
        </p>
      )}

      {!overage.byBalance && overage.unpaid > overage.takenBack && (
        <div className={styles.notice} role="alert">
          <p>
            {centsText(overage.unpaid - overage.takenBack)} of use above the plan isn&apos;t paid, so games stop at what the plan includes. Check the card under <Link href="/dashboard/plans">Plans</Link>, then try again.
          </p>
          <button type="button" className={styles.save} disabled={pending} onClick={() => void retry()}>
            {pending ? "Trying" : "Try again"}
          </button>
        </div>
      )}

      {overage.reached && (overage.byBalance || overage.unpaid === 0) && (
        <p className={styles.notice} role="alert">
          {overage.byBalance ? "The credit of the plan and the balance are used up." : "The limit is reached."} Plugins, loops, rooms, the Realtime Database, the cache, file downloads and mails of your code from an address from
          Ansekai wait until next month or {overage.byBalance ? "more balance" : "a higher limit"}. Sign in and Player Data go on.
        </p>
      )}

      <form
        className={styles.editor}
        onSubmit={(event) => {
          event.preventDefault();
          void save(typed);
        }}
      >
        <label htmlFor={game ? "game-limit" : "account-limit"}>Monthly limit</label>

        <div className={styles.field}>
          <span aria-hidden="true">$</span>
          <input id={game ? "game-limit" : "account-limit"} inputMode="decimal" value={text} disabled={!overage.chargeable} onChange={(event) => setText(event.target.value)} />
          <button type="submit" className={styles.save} disabled={pending || !overage.chargeable || typed === current}>
            {pending ? "Saving" : "Save"}
          </button>
        </div>

        <div className={styles.steps} role="group" aria-label="Quick amounts">
          {steps.map((cents) => (
            <button key={cents} type="button" aria-pressed={current === cents} disabled={pending || !overage.chargeable} onClick={() => void save(cents)}>
              {cents === 0 ? "Off" : centsText(cents)}
            </button>
          ))}
          {game && left > 0 && !steps.includes(left) && (
            <button type="button" aria-pressed={current === left} disabled={pending || !overage.chargeable} onClick={() => void save(left)}>
              All {centsText(left)}
            </button>
          )}
        </div>
      </form>

      <p className={message?.problem ? styles.problem : styles.note} role={message?.problem ? "alert" : "status"}>
        {message?.text ??
          (overage.byBalance ? (
            <>
              What goes above the plan is paid from your balance, up to where it stops. <Link href="/dashboard/balance">Balance</Link>
            </>
          ) : !overage.chargeable ? (
            <>
              Going above the plan needs a paid subscription, until then games stop at what the plan includes. <Link href="/dashboard/plans">See the plans</Link>
            </>
          ) : game ? (
            <>
              The account allows {centsText(overage.limit)}, {centsText(left)} of it is open to this game. <Link href="/dashboard/account">Account limit</Link>
            </>
          ) : (
            `Use above the plan is charged each week once it passes $1. At the limit what costs waits, sign in and saves go on.`
          ))}
      </p>

      {!game && overage.games.length > 0 && (
        <div className={styles.games}>
          <h3>Games</h3>
          <ul>
            {overage.games.map((item) => (
              <li key={item.id}>
                <Link href={`/dashboard/games/${item.id}/settings`}>
                  <span>{item.name}</span>
                  <b>{item.limit === 0 ? "Off" : centsText(item.limit)}</b>
                </Link>
              </li>
            ))}
          </ul>
        </div>
      )}
    </section>
  );
}
