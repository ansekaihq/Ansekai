"use client";

import { useRouter } from "next/navigation";
import { useEffect, useRef, useState } from "react";

import { LegalLinks } from "@/components/legal/legal-links";
import { dayText, planName, type Balance, type Overage, type UsageCharge } from "@/lib/billing";
import type { PlanId } from "@/lib/site-data";
import { loadPaddle, onPaddleEvent } from "@/lib/paddle";

import styles from "./balance.module.css";

const legalNames = { terms: "Terms of Service", privacy: "Privacy Policy", refunds: "Refund Policy" };

function dollars(cents: number) {
  return `${cents < 0 ? "-" : ""}$${(Math.abs(cents) / 100).toFixed(2)}`;
}

// The first day of the next month, when the credit of the plan starts again
function renewal() {
  const now = new Date();

  return dayText(new Date(Date.UTC(now.getUTCFullYear(), now.getUTCMonth() + 1, 1)).toISOString());
}

type Props = {
  balance: Balance;
  overage: Overage;
  charges: UsageCharge[];
  plan: PlanId;
  environment: "sandbox" | "production";
  clientToken: string;
};

// The balance on its own page: the credit of the plan and what was added, adding more through the overlay of Paddle,
// the stops of Solo and what the balance paid for
export function BalanceView({ balance, overage, charges, plan, environment, clientToken }: Props) {
  const router = useRouter();
  const solo = plan === "solo";
  const byBalance = solo || overage.byBalance === true; // No card behind the plan, like one that was given
  const creditLeft = Math.max(overage.credit - overage.used, 0);
  const creditShare = overage.credit > 0 ? (creditLeft / overage.credit) * 100 : 0;

  const [typed, setTyped] = useState(((balance.amounts[1] ?? balance.amounts[0]) / 100).toString());
  const amount = Math.round(Number(typed) * 100);
  const fits = Number.isFinite(amount) && amount >= balance.minCents && amount <= balance.maxCents;
  const [accepted, setAccepted] = useState(false);
  const [pending, setPending] = useState(false);
  const [waiting, setWaiting] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const before = useRef(balance.cents);

  const [stops, setStops] = useState({ regions: (balance.stopRegionsCents / 100).toFixed(2), game: (balance.stopGameCents / 100).toFixed(2) });
  const [stopsNote, setStopsNote] = useState<{ ok: boolean; text: string } | null>(null);

  // The webhook puts the payment on the balance, the page looks again until it shows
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

  async function topUp() {
    setPending(true);
    setProblem(null);
    before.current = balance.cents;

    try {
      const response = await fetch("/api/billing/topup", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ cents: amount, acceptTerms: true }) });
      const answer = (await response.json().catch(() => ({}))) as { error?: string; message?: string; transactionId?: string };

      if (!response.ok || !answer.transactionId) {
        setProblem(
          answer.error === "email_required"
            ? "Your account has no email yet, Paddle sends the invoices to one. The admin adds it on the Setup page of the admin side."
            : answer.error === "balance_unavailable"
              ? "Balances can't be bought on this server yet."
              : answer.error === "too_many_topups"
                ? "That was many top-ups in an hour. Finish an open one or try again later."
                : (answer.message ?? "Something went wrong. Try again."),
        );
      } else {
        const paddle = await loadPaddle(environment, clientToken);

        paddle.Checkout.open({ transactionId: answer.transactionId, settings: { displayMode: "overlay", theme: "light", allowLogout: false, showAddDiscounts: false } });
      }
    } catch {
      setProblem("Can't reach the server or Paddle. Check your connection and that nothing blocks cdn.paddle.com.");
    }

    setPending(false);
  }

  // Both stops keep a little of the balance, so what runs can end by itself
  async function saveStops() {
    setStopsNote(null);

    const response = await fetch("/api/billing/stops", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      // Without the field for more regions its stop follows the one of the game
      body: JSON.stringify({ regionsCents: Math.round((solo ? Number(stops.regions) : Math.max(Number(stops.regions), Number(stops.game))) * 100), gameCents: Math.round(Number(stops.game) * 100) }),
    }).catch(() => null);
    const answer = (await response?.json().catch(() => ({}))) as { error?: string } | undefined;

    if (response?.ok) {
      setStopsNote({ ok: true, text: "Saved." });
      router.refresh();
      return;
    }

    setStopsNote({
      ok: false,
      text:
        answer?.error === "regions_below_game"
          ? "More regions have to stop at the same amount as the game or before it."
          : answer?.error === "invalid_amount"
            ? "More regions keep $1.00 at least and the game $0.50."
            : "Couldn't save that. Try again.",
    });
  }

  const history = [
    ...balance.topups.map((topup) => ({ at: topup.at, text: "Added", cents: topup.cents, note: topup.refundedCents > 0 ? `${dollars(topup.refundedCents)} refunded` : "" })),
    ...(balance.gifts ?? []).map((gift) => ({ at: gift.at, text: "Gift", cents: gift.cents, note: "" })),
    ...charges.map((charge) => ({ at: charge.at, text: solo ? "Use above the credit" : `Use above ${planName(plan)}`, cents: -charge.cents, note: "" })),
  ].sort((a, b) => b.at.localeCompare(a.at));

  return (
    <>
      <section className={styles.stats} aria-label="Balance">
        <div className={`${styles.stat} ${styles.total}`}>
          <span>Available</span>
          <strong>{dollars(creditLeft + balance.cents)}</strong>
          <small>{solo ? "Rooms in more regions and use above the credit spend it." : byBalance ? `Use above ${planName(plan)} spends it.` : `Use above ${planName(plan)} spends it before your card.`}</small>
        </div>

        <div className={styles.stat}>
          <span>Plan credit</span>
          <strong>{dollars(creditLeft)}</strong>
          <div className={styles.meter} role="meter" aria-valuemin={0} aria-valuemax={overage.credit} aria-valuenow={creditLeft} aria-label="Plan credit left">
            <i style={{ width: `${creditShare}%` }} />
          </div>
          <small>
            Of {dollars(overage.credit)} this month, starts again on {renewal()}. Goes first.
          </small>
        </div>

        <div className={styles.stat}>
          <span>Added</span>
          <strong>{dollars(balance.cents)}</strong>
          <small>Never expires. Goes after the plan credit{byBalance ? "." : ", before your card."}</small>
        </div>
      </section>

      <div className={styles.grid}>
        <section className={styles.card} aria-labelledby="add-title">
          <h2 id="add-title">Add balance</h2>

          <div className={styles.amounts} role="radiogroup" aria-label="Amount">
            {balance.amounts.map((cents) => (
              <button key={cents} type="button" role="radio" aria-checked={amount === cents} className={styles.amount} onClick={() => setTyped((cents / 100).toString())}>
                {dollars(cents).replace(".00", "")}
              </button>
            ))}
          </div>

          <label className={styles.custom}>
            <span>Or any amount</span>
            <span className={styles.money}>
              $
              <input type="number" inputMode="decimal" min={balance.minCents / 100} max={balance.maxCents / 100} step="1" value={typed} onChange={(event) => setTyped(event.target.value)} />
            </span>
          </label>
          {!fits && typed !== "" && (
            <p className={styles.error}>
              From {dollars(balance.minCents)} to {dollars(balance.maxCents).replace(".00", "")} at once.
            </p>
          )}

          <label className={styles.accept}>
            <input type="checkbox" checked={accepted} onChange={(event) => setAccepted(event.target.checked)} />
            <span>
              <LegalLinks text="I have read and accept the {terms}, the {refunds} and the {privacy}." names={legalNames} />
            </span>
          </label>

          <button type="button" className={styles.pay} disabled={!accepted || !fits || pending || waiting} onClick={() => void topUp()}>
            {waiting ? "Adding it to your balance..." : pending ? "Opening Paddle..." : fits ? `Add ${dollars(amount)}` : "Add balance"}
          </button>

          {problem && (
            <p className={styles.error} role="alert">
              {problem}
            </p>
          )}
          <p className={styles.fine}>Paddle takes the payment, handles the taxes and sends the invoice. The card never reaches this server.</p>
        </section>

        {byBalance ? (
          <section className={styles.card} aria-labelledby="stops-title">
            <h2 id="stops-title">When it runs low</h2>
            <p className={styles.hint}>{solo ? "Both stop smoothly: nothing" : "It stops smoothly: nothing"} new starts, rooms that run end by themselves, paid from what is left.</p>

            {solo && (
            <label className={styles.stop}>
              <span>
                <b>Stop more regions at</b>
                <small>New rooms open only in your first region and the home of the game. $1.00 at least.</small>
              </span>
              <span className={styles.money}>
                $
                <input type="number" inputMode="decimal" min="1" step="0.5" value={stops.regions} onChange={(event) => setStops({ ...stops, regions: event.target.value })} />
              </span>
            </label>
            )}

            <label className={styles.stop}>
              <span>
                <b>Stop the game at</b>
                <small>Players can&apos;t start anything new until you add more. $0.50 at least.</small>
              </span>
              <span className={styles.money}>
                $
                <input type="number" inputMode="decimal" min="0.5" step="0.5" value={stops.game} onChange={(event) => setStops({ ...stops, game: event.target.value })} />
              </span>
            </label>

            <div className={styles.save}>
              <button type="button" className={styles.quiet} onClick={() => void saveStops()}>
                Save
              </button>
              {stopsNote && (
                <span className={stopsNote.ok ? styles.saved : styles.error} role="status">
                  {stopsNote.text}
                </span>
              )}
            </div>
          </section>
        ) : (
          <section className={styles.card} aria-labelledby="order-title">
            <h2 id="order-title">What pays first</h2>
            <ol className={styles.order}>
              <li>The credit of {planName(plan)}, every month.</li>
              <li>The balance you added.</li>
              <li>Your card, every week, up to the limits on the Plan page.</li>
            </ol>
          </section>
        )}
      </div>


      {history.length > 0 && (
        <section className={styles.card} aria-labelledby="history-title">
          <h2 id="history-title">History</h2>
          <ul className={styles.history}>
            {history.map((item) => (
              <li key={`${item.at}${item.text}`}>
                <span>
                  {item.text}
                  <small>
                    {dayText(item.at)}
                    {item.note && ` · ${item.note}`}
                  </small>
                </span>
                <b data-sign={item.cents < 0 ? "minus" : "plus"}>{item.cents < 0 ? dollars(item.cents) : `+${dollars(item.cents)}`}</b>
              </li>
            ))}
          </ul>
        </section>
      )}
    </>
  );
}
