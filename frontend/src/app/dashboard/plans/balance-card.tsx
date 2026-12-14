"use client";

import { useRouter } from "next/navigation";
import { useEffect, useRef, useState } from "react";

import { LegalLinks } from "@/components/legal/legal-links";
import { dayText, type Balance } from "@/lib/billing";
import { loadPaddle, onPaddleEvent } from "@/lib/paddle";

import styles from "./plans.module.css";

const legalNames = { terms: "Terms of Service", privacy: "Privacy Policy", refunds: "Refund Policy" };

function dollars(cents: number) {
  return `${cents < 0 ? "-" : ""}$${(Math.abs(cents) / 100).toFixed(2)}`;
}

// Money paid ahead: Solo games spend it on regions above the plan, a plan pays its use above it from it before the card; Paddle takes the payment in its overlay
export function BalanceCard({ balance, environment, clientToken }: { balance: Balance; environment: "sandbox" | "production"; clientToken: string }) {
  const router = useRouter();
  const [accepted, setAccepted] = useState(false);
  const [pending, setPending] = useState(0);
  const [problem, setProblem] = useState<string | null>(null);
  const [waiting, setWaiting] = useState(false);
  const before = useRef(balance.cents);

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
          <h2>Balance: {dollars(balance.cents)}</h2>
          <p>Paid ahead, it never expires. On Solo it pays for rooms in more regions, on a plan it pays the use above the plan before your card.</p>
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
