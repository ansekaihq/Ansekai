"use client";

import { useRouter } from "next/navigation";
import { useEffect, useRef, useState } from "react";

import { LegalLinks } from "@/components/legal/legal-links";
import { dayText, type Balance, type Overage } from "@/lib/billing";
import { loadPaddle, onPaddleEvent } from "@/lib/paddle";

import styles from "./plans.module.css";

const legalNames = { terms: "Terms of Service", privacy: "Privacy Policy", refunds: "Refund Policy" };

function dollars(cents: number) {
  return `${cents < 0 ? "-" : ""}$${(Math.abs(cents) / 100).toFixed(2)}`;
}

// Money paid ahead: Solo games spend it on regions above the plan, a plan pays its use above it from it before the card; Paddle takes the payment in its overlay
export function BalanceCard({
  balance,
  overage,
  solo,
  environment,
  clientToken,
}: {
  balance: Balance;
  overage: Overage;
  solo: boolean;
  environment: "sandbox" | "production";
  clientToken: string;
}) {
  const router = useRouter();
  const [accepted, setAccepted] = useState(false);
  const [pending, setPending] = useState(0);
  const [problem, setProblem] = useState<string | null>(null);
  const [waiting, setWaiting] = useState(false);
  const before = useRef(balance.cents);
  const [stops, setStops] = useState({ regions: (balance.stopRegionsCents / 100).toFixed(2), game: (balance.stopGameCents / 100).toFixed(2) });
  const [stopsNote, setStopsNote] = useState<string | null>(null);
  const creditLeft = Math.max(overage.credit - overage.used, 0);

  // The webhook puts the payment on the balance, the card looks again until it shows
  useEffect(
    () =>
      onPaddleEvent((event) => {
        if (event.name !== "checkout.completed") {
          return;
        }

        setWaiting(true);

        const started = Date.now();
        const look = async () => {
          const response = await fetch("/api/billing", { cache: "no-store" }).catch(() => null);
          const body = response?.ok ? ((await response.json()) as { balance?: Balance }) : null;

          if ((body?.balance && body.balance.cents !== before.current) || Date.now() - started > 60_000) {
            setWaiting(false);
            router.refresh();
            return;
          }

          setTimeout(() => void look(), 1500);
        };

        void look();
      }),
    [router],
  );

  // Where Solo stops spending: both keep a little of the balance so what runs can end by itself
  async function saveStops() {
    setStopsNote(null);

    const response = await fetch("/api/billing/stops", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ regionsCents: Math.round(Number(stops.regions) * 100), gameCents: Math.round(Number(stops.game) * 100) }),
    }).catch(() => null);
    const answer = (await response?.json().catch(() => ({}))) as { error?: string } | undefined;

    setStopsNote(
      response?.ok
        ? "Saved."
        : answer?.error === "regions_below_game"
          ? "Regions have to stop at the same balance as the game or before it."
          : answer?.error === "invalid_amount"
            ? "Regions keep $1.00 at least and the game $0.50, so what runs can end by itself."
            : "Couldn't save that. Try again.",
    );

    if (response?.ok) {
      router.refresh();
    }
  }

  async function topUp(cents: number) {
    setPending(cents);
    setProblem(null);
    before.current = balance.cents;

    try {
      const response = await fetch("/api/billing/topup", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ cents, acceptTerms: true }) });
      const answer = (await response.json().catch(() => ({}))) as { error?: string; message?: string; transactionId?: string };

      if (!response.ok || !answer.transactionId) {
        setProblem(
          answer.error === "email_required"
            ? "Your account has no email yet, Paddle sends the invoices to one. The admin adds it on the Setup page of the admin side."
            : answer.error === "balance_unavailable"
              ? "Balances can't be bought on this server yet."
              : (answer.message ?? "Something went wrong. Try again."),
        );
      } else {
        const paddle = await loadPaddle(environment, clientToken);

        paddle.Checkout.open({ transactionId: answer.transactionId, settings: { displayMode: "overlay", theme: "light", allowLogout: false, showAddDiscounts: false } });
      }
    } catch {
      setProblem("Can't reach the server or Paddle. Check your connection and that nothing blocks cdn.paddle.com.");
    }

    setPending(0);
  }

  return (
    <section className={styles.subscription} aria-label="Balance">
      <div className={styles.subscriptionHead}>
        <div>
          <h2>Balance: {dollars(creditLeft + balance.cents)}</h2>
          <p>
            {dollars(creditLeft)} of plan credit left this month, it starts again on the 1st. {dollars(balance.cents)} you added, it never expires. Plan credit goes first,{" "}
            {solo ? "then what you added. Without it Solo stops at its credit." : "then what you added, then your card."}
          </p>
        </div>

        <div className={styles.subscriptionActions}>
          {balance.amounts.map((cents) => (
            <button key={cents} type="button" className={styles.quiet} disabled={!accepted || pending !== 0 || waiting} onClick={() => void topUp(cents)}>
              {pending === cents ? "Opening..." : `Add ${dollars(cents)}`}
            </button>
          ))}
        </div>
      </div>

      <label className={styles.fine}>
        <input type="checkbox" checked={accepted} onChange={(event) => setAccepted(event.target.checked)} />{" "}
        <LegalLinks text="I have read and accept the {terms}, the {refunds} and the {privacy}." names={legalNames} />
      </label>

      {solo && (
        <div className={styles.fine}>
          <label>
            Stop rooms in more regions at ${" "}
            <input type="number" min="1" step="0.5" value={stops.regions} onChange={(event) => setStops({ ...stops, regions: event.target.value })} />
          </label>{" "}
          <label>
            Stop the game at ${" "}
            <input type="number" min="0.5" step="0.5" value={stops.game} onChange={(event) => setStops({ ...stops, game: event.target.value })} />
          </label>{" "}
          <button type="button" className={styles.quiet} onClick={() => void saveStops()}>
            Save
          </button>
          <p>
            When what you added drops to these, more regions open no new rooms and then the game takes nothing new. Rooms that run end by themselves, paid from what is left.
            {stopsNote && ` ${stopsNote}`}
          </p>
        </div>
      )}

      {waiting && (
        <p className={styles.fine} role="status">
          Payment received. Adding it to your balance...
        </p>
      )}

      {problem && (
        <p className={styles.error} role="alert">
          {problem}
        </p>
      )}

      {balance.topups.length > 0 && (
        <div className={styles.charges}>
          <h3>Top-ups</h3>
          <ul>
            {balance.topups.map((topup) => (
              <li key={topup.at}>
                <span>{dayText(topup.at)}</span>
                <b>{dollars(topup.cents)}</b>
                {topup.refundedCents > 0 && <small>{dollars(topup.refundedCents)} refunded</small>}
              </li>
            ))}
          </ul>
        </div>
      )}
    </section>
  );
}
